#![cfg_attr(all(windows, not(debug_assertions)), windows_subsystem = "windows")]

use std::collections::{HashMap, HashSet};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use anyhow::Result;
use cangjie_core::{engine::Engine, table::CodeTable};
use cangjie_llm::{Completer, OllamaCompleter};
use cangjie_memory::{is_cjk, MemoryStore};
use serde::{Deserialize, Serialize};
use tokio::io::{AsyncBufReadExt, AsyncRead, AsyncWrite, AsyncWriteExt, BufReader};
#[cfg(unix)]
use tokio::net::UnixListener;

#[derive(Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
enum Request {
    /// Look up characters by exact Cangjie code.
    Query { code: String },
    /// Look up characters for all codes starting with the given prefix.
    QueryPrefix { prefix: String },
    /// Context- and frequency-aware lookup returning both exact and prefix matches.
    QuerySmart {
        code: String,
        #[serde(default)]
        prev_char: Option<String>,
        #[serde(default = "default_smart_limit")]
        limit: usize,
    },
    /// Predict likely next words/phrases continuing from `context` (user memory first, then starter dictionary).
    Predict {
        context: String,
        #[serde(default = "default_predict_limit")]
        limit: usize,
    },
    /// Search recorded phrases by text prefix (memory only).
    QueryPhrase {
        prefix: String,
        #[serde(default = "default_limit")]
        limit: usize,
    },
    /// Memory-first completion; falls back to LLM if memory has fewer than `limit` hits.
    Complete {
        context: String,
        #[serde(default = "default_limit")]
        limit: usize,
    },
    /// Record a completed phrase into memory.
    RecordPhrase { phrase: String },
    /// Record a commit with Cangjie code + committed text + preceding context.
    RecordCommit {
        #[serde(default)]
        code: Option<String>,
        text: String,
        #[serde(default)]
        context: String,
    },
}

fn default_limit() -> usize { 5 }
fn default_smart_limit() -> usize { 9 }
fn default_predict_limit() -> usize { 7 }

#[derive(Serialize)]
struct Response {
    #[serde(skip_serializing_if = "Option::is_none")]
    candidates: Option<Vec<String>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    exact: Option<Vec<String>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    prefix: Option<Vec<String>>,
    #[serde(skip_serializing_if = "Option::is_none")]
    error: Option<String>,
}

impl Response {
    fn ok(candidates: Vec<String>) -> Self {
        Self { candidates: Some(candidates), exact: None, prefix: None, error: None }
    }
    fn smart(exact: Vec<String>, prefix: Vec<String>) -> Self {
        Self { candidates: None, exact: Some(exact), prefix: Some(prefix), error: None }
    }
    fn empty() -> Self {
        Self { candidates: None, exact: None, prefix: None, error: None }
    }
    fn err(msg: impl ToString) -> Self {
        Self { candidates: None, exact: None, prefix: None, error: Some(msg.to_string()) }
    }
}

/// Fast in-memory index for starter Traditional Chinese phrases.
struct StarterPhrases {
    /// Maps prefix (len 1..=3 chars) -> list of continuation strings in priority order.
    by_prefix: HashMap<String, Vec<String>>,
    /// Set of known 2-char bigrams (prev_ch, next_ch) for context boosting.
    bigrams: HashSet<(String, String)>,
    /// Set of common characters appearing in the starter phrase dictionary.
    common_chars: HashSet<String>,
}

impl StarterPhrases {
    fn empty() -> Self {
        Self {
            by_prefix: HashMap::new(),
            bigrams: HashSet::new(),
            common_chars: HashSet::new(),
        }
    }

    fn load_file(path: &PathBuf) -> Self {
        let Ok(content) = std::fs::read_to_string(path) else {
            return Self::empty();
        };
        let mut by_prefix: HashMap<String, Vec<String>> = HashMap::new();
        let mut bigrams: HashSet<(String, String)> = HashSet::new();
        let mut common_chars: HashSet<String> = HashSet::new();
        let mut seen_phrases: HashSet<String> = HashSet::new();

        for raw in content.lines() {
            let phrase = raw.trim();
            if phrase.is_empty() || phrase.starts_with('#') {
                continue;
            }
            if !seen_phrases.insert(phrase.to_string()) {
                continue;
            }
            let chars: Vec<char> = phrase.chars().collect();
            for &ch in &chars {
                common_chars.insert(ch.to_string());
            }
            if chars.len() < 2 {
                continue;
            }
            for pair in chars.windows(2) {
                bigrams.insert((pair[0].to_string(), pair[1].to_string()));
            }
            let max_prefix = (chars.len() - 1).min(3);
            for plen in 1..=max_prefix {
                let prefix: String = chars[..plen].iter().collect();
                let rest: String = chars[plen..].iter().collect();
                let entry = by_prefix.entry(prefix).or_default();
                if !entry.contains(&rest) {
                    entry.push(rest);
                }
            }
        }

        Self { by_prefix, bigrams, common_chars }
    }
}

struct State {
    engine:    Engine,
    memory:    Mutex<MemoryStore>,
    starter:   StarterPhrases,
    completer: Option<Box<dyn Completer>>,
}

// Safety: OllamaCompleter (reqwest::Client) is Send+Sync; Mutex<MemoryStore> is Send+Sync.
unsafe impl Send for State {}
unsafe impl Sync for State {}

fn load_config_env(path: &Path) -> HashMap<String, String> {
    let mut map = HashMap::new();
    let Ok(content) = std::fs::read_to_string(path) else {
        return map;
    };
    for raw in content.lines() {
        let line = raw.trim();
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        if let Some((k, v)) = line.split_once('=') {
            let key = k.trim();
            let val = v.trim();
            if !key.is_empty() {
                map.insert(key.to_string(), val.to_string());
            }
        }
    }
    map
}

fn get_config(key: &str, file_cfg: &HashMap<String, String>) -> Option<String> {
    std::env::var(key)
        .ok()
        .filter(|s| !s.is_empty())
        .or_else(|| file_cfg.get(key).filter(|s| !s.is_empty()).cloned())
}

fn default_data_dir() -> Option<PathBuf> {
    #[cfg(windows)]
    {
        std::env::var_os("LOCALAPPDATA").map(|dir| PathBuf::from(dir).join("cangjie-ai"))
    }
    #[cfg(not(windows))]
    {
        None
    }
}

fn resolve_data_file(filename: &str) -> PathBuf {
    if let Ok(exe) = std::env::current_exe() {
        if let Some(exe_dir) = exe.parent() {
            let candidates = [
                exe_dir.join("data").join(filename),
                exe_dir.join(filename),
                exe_dir.join("..").join("data").join(filename),
            ];
            for cand in candidates {
                if cand.is_file() {
                    return cand;
                }
            }
        }
    }
    PathBuf::from("data").join(filename)
}

#[tokio::main]
async fn main() -> Result<()> {
    let file_cfg = default_data_dir()
        .map(|d| load_config_env(&d.join("config.env")))
        .unwrap_or_default();

    let table_path = get_config("CANGJIE_TABLE", &file_cfg)
        .map(PathBuf::from)
        .unwrap_or_else(|| resolve_data_file("cangjie5.txt"));

    let phrases_path = get_config("CANGJIE_PHRASES", &file_cfg)
        .map(PathBuf::from)
        .unwrap_or_else(|| {
            table_path
                .parent()
                .map(|p| p.join("phrases_zh_hant.txt"))
                .filter(|p| p.is_file())
                .unwrap_or_else(|| resolve_data_file("phrases_zh_hant.txt"))
        });

    let db_path = get_config("CANGJIE_DB", &file_cfg).unwrap_or_else(|| {
        if let Some(dir) = default_data_dir() {
            dir.join("memory.db").to_string_lossy().into_owned()
        } else {
            "data/memory.db".to_string()
        }
    });

    if let Some(parent) = Path::new(&db_path).parent() {
        if !parent.as_os_str().is_empty() {
            std::fs::create_dir_all(parent)?;
        }
    }

    let table = CodeTable::load_file(&table_path)?;
    eprintln!("載入碼表：{} 個條目（{}）", table.len(), table_path.display());

    let starter = StarterPhrases::load_file(&phrases_path);
    eprintln!(
        "載入繁中常用詞庫：{} 個前綴索引、{} 個雙字搭配",
        starter.by_prefix.len(),
        starter.bigrams.len()
    );

    let memory = MemoryStore::open(&db_path)?;
    eprintln!("記憶資料庫：{db_path}");

    // LLM completer is optional — only enabled when CANGJIE_OLLAMA_URL is set.
    let completer: Option<Box<dyn Completer>> =
        get_config("CANGJIE_OLLAMA_URL", &file_cfg).map(|url| {
            let model = get_config("CANGJIE_OLLAMA_MODEL", &file_cfg)
                .unwrap_or_else(|| "qwen2.5:3b".to_string());
            eprintln!("Ollama 補全：{url}  model={model}");
            Box::new(OllamaCompleter::new(url, model)) as Box<dyn Completer>
        });

    if completer.is_none() {
        eprintln!("（純本地模式：詞頻學習＋詞組記憶＋繁中常用詞聯想已啟用）");
    }

    let state = Arc::new(State {
        engine: Engine::new(table),
        memory: Mutex::new(memory),
        starter,
        completer,
    });

    #[cfg(unix)]
    {
        let socket_path = get_config("CANGJIE_SOCKET", &file_cfg)
            .unwrap_or_else(|| "/tmp/cangjie-ai.sock".to_string());

        let _ = std::fs::remove_file(&socket_path);
        let listener = UnixListener::bind(&socket_path)?;
        eprintln!("cangjie-daemon 監聽中：{socket_path}");

        loop {
            let (stream, _) = listener.accept().await?;
            let state = state.clone();
            tokio::spawn(handle_connection(stream, state));
        }
    }

    #[cfg(windows)]
    {
        let pipe_name = get_config("CANGJIE_PIPE", &file_cfg)
            .or_else(|| {
                get_config("CANGJIE_SOCKET", &file_cfg)
                    .filter(|s| s.starts_with(r"\\.\pipe\"))
            })
            .unwrap_or_else(|| r"\\.\pipe\cangjie-ai".to_string());

        win_pipe::serve(&pipe_name, state).await
    }
}

#[cfg(windows)]
mod win_pipe {
    use super::{handle_connection, State};
    use anyhow::Result;
    use std::ffi::c_void;
    use std::io;
    use std::ptr;
    use std::sync::Arc;
    use std::time::Duration;
    use tokio::net::windows::named_pipe::{NamedPipeServer, ServerOptions};

    const SDDL_REVISION_1: u32 = 1;
    const ERROR_ACCESS_DENIED: i32 = 5;
    const ERROR_PIPE_BUSY: i32 = 231;

    // Grants:
    // - SY (Local System), BA (Administrators), AU (Authenticated Users): Full Control (GA)
    // - AC (ALL APPLICATION PACKAGES, S-1-15-2-1): Generic Read/Write (GRGW)
    // - S-1-15-2-2 (ALL RESTRICTED APPLICATION PACKAGES): Generic Read/Write (GRGW)
    // - Low Mandatory Integrity Label (LW) so Low-IL / AppContainer TSF clients can write.
    const SDDL_APPCONTAINER: &str =
        "D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;AU)(A;;GRGW;;;AC)(A;;GRGW;;;S-1-15-2-2)S:(ML;;NW;;;LW)";
    const SDDL_APPCONTAINER_FALLBACK: &str =
        "D:(A;;GA;;;SY)(A;;GA;;;BA)(A;;GA;;;AU)(A;;GRGW;;;AC)S:(ML;;NW;;;LW)";

    #[repr(C)]
    #[allow(non_camel_case_types)]
    struct SECURITY_ATTRIBUTES {
        n_length: u32,
        lp_security_descriptor: *mut c_void,
        b_inherit_handle: i32,
    }

    #[link(name = "advapi32")]
    extern "system" {
        fn ConvertStringSecurityDescriptorToSecurityDescriptorW(
            string_security_descriptor: *const u16,
            string_sd_revision: u32,
            security_descriptor: *mut *mut c_void,
            security_descriptor_size: *mut u32,
        ) -> i32;
    }

    #[link(name = "kernel32")]
    extern "system" {
        fn LocalFree(h_mem: *mut c_void) -> *mut c_void;
    }

    struct SecurityDescriptorGuard(*mut c_void);

    impl Drop for SecurityDescriptorGuard {
        fn drop(&mut self) {
            if !self.0.is_null() {
                unsafe {
                    LocalFree(self.0);
                }
            }
        }
    }

    fn parse_sddl(sddl: &str) -> io::Result<SecurityDescriptorGuard> {
        let wide: Vec<u16> = sddl.encode_utf16().chain(std::iter::once(0)).collect();
        let mut sd: *mut c_void = ptr::null_mut();
        let ok = unsafe {
            ConvertStringSecurityDescriptorToSecurityDescriptorW(
                wide.as_ptr(),
                SDDL_REVISION_1,
                &mut sd,
                ptr::null_mut(),
            )
        };
        if ok == 0 {
            Err(io::Error::last_os_error())
        } else {
            Ok(SecurityDescriptorGuard(sd))
        }
    }

    fn create_pipe_instance(pipe_name: &str, first: bool) -> io::Result<NamedPipeServer> {
        let sd_guard = parse_sddl(SDDL_APPCONTAINER)
            .or_else(|_| parse_sddl(SDDL_APPCONTAINER_FALLBACK))?;

        let mut sa = SECURITY_ATTRIBUTES {
            n_length: std::mem::size_of::<SECURITY_ATTRIBUTES>() as u32,
            lp_security_descriptor: sd_guard.0,
            b_inherit_handle: 0,
        };

        let mut opts = ServerOptions::new();
        opts.first_pipe_instance(first)
            .reject_remote_clients(true)
            .in_buffer_size(65_536)
            .out_buffer_size(65_536);

        unsafe {
            opts.create_with_security_attributes_raw(
                pipe_name,
                &mut sa as *mut SECURITY_ATTRIBUTES as *mut c_void,
            )
        }
    }

    pub async fn serve(pipe_name: &str, state: Arc<State>) -> Result<()> {
        let mut server = match create_pipe_instance(pipe_name, true) {
            Ok(s) => s,
            Err(e)
                if matches!(
                    e.raw_os_error(),
                    Some(ERROR_ACCESS_DENIED) | Some(ERROR_PIPE_BUSY)
                ) =>
            {
                eprintln!("另一個 cangjie-daemon 已在監聽 {pipe_name}，結束重複實例");
                return Ok(());
            }
            Err(e) => return Err(e.into()),
        };

        eprintln!("cangjie-daemon Named Pipe 監聽中：{pipe_name}（已啟用 AppContainer ACL）");

        loop {
            match server.connect().await {
                Ok(()) => {
                    let connected = server;
                    // Create the next pipe instance immediately before spawning the handler.
                    server = loop {
                        match create_pipe_instance(pipe_name, false) {
                            Ok(next) => break next,
                            Err(e) => {
                                eprintln!("建立下一個 Named Pipe 實例失敗：{e}");
                                tokio::time::sleep(Duration::from_millis(50)).await;
                            }
                        }
                    };
                    let state = state.clone();
                    tokio::spawn(handle_connection(connected, state));
                }
                Err(e) => {
                    eprintln!("Named Pipe 連線錯誤：{e}");
                    server = loop {
                        match create_pipe_instance(pipe_name, false) {
                            Ok(next) => break next,
                            Err(err) => {
                                eprintln!("重建 Named Pipe 失敗：{err}");
                                tokio::time::sleep(Duration::from_millis(100)).await;
                            }
                        }
                    };
                }
            }
        }
    }
}

async fn handle_connection<S>(stream: S, state: Arc<State>)
where
    S: AsyncRead + AsyncWrite + Unpin,
{
    let (reader, mut writer) = tokio::io::split(stream);
    let mut lines = BufReader::new(reader).lines();

    while let Ok(Some(line)) = lines.next_line().await {
        let response = handle_request(&line, &state).await;
        let mut json = serde_json::to_string(&response).unwrap();
        json.push('\n');
        if writer.write_all(json.as_bytes()).await.is_err() {
            break;
        }
        let _ = writer.flush().await;
    }
}

fn is_bmp(s: &str) -> bool {
    s.chars().next().map(|c| (c as u32) <= 0xFFFF).unwrap_or(true)
}

fn rank_candidates(
    raw: Vec<String>,
    code: &str,
    prev_char: Option<&str>,
    state: &State,
) -> Vec<String> {
    if raw.len() <= 1 {
        return raw;
    }

    let (code_scores, bigram_scores, char_freqs) = {
        let mem = state.memory.lock().unwrap();
        let cs = mem.code_choice_scores(code).unwrap_or_default();
        let bs = prev_char
            .and_then(|p| mem.bigram_scores(p).ok())
            .unwrap_or_default();
        let cf = mem.char_frequencies(&raw).unwrap_or_default();
        (cs, bs, cf)
    };

    let mut indexed: Vec<(usize, String)> = raw.into_iter().enumerate().collect();
    indexed.sort_by(|(idx_a, a), (idx_b, b)| {
        let score = |ch: &str| -> (i64, i64, i64, i64, i64, i64) {
            // 1. User bigram transition match (strongest contextual signal!)
            let user_bigram = bigram_scores.get(ch).map(|&(f, _)| f).unwrap_or(0);
            // 2. Starter dictionary bigram match with prev_char
            let starter_bigram = prev_char
                .map(|p| {
                    if state.starter.bigrams.contains(&(p.to_string(), ch.to_string())) {
                        1
                    } else {
                        0
                    }
                })
                .unwrap_or(0);
            // 3. Personal choice frequency for this exact Cangjie code
            let (code_freq, code_last) = code_scores.get(ch).copied().unwrap_or((0, 0));
            // 4. Global personal char frequency
            let global_freq = char_freqs.get(ch).copied().unwrap_or(0);
            // 5. Commonness (BMP + in starter dictionary) so rare Ext-B glyphs sink to bottom
            let common = (if is_bmp(ch) { 2 } else { 0 })
                + (if state.starter.common_chars.contains(ch) { 1 } else { 0 });

            // Combine personal bigram + starter bigram into top ranking tiers
            let context_tier = if user_bigram > 0 {
                200 + user_bigram
            } else if starter_bigram > 0 {
                100
            } else {
                0
            };

            (context_tier, code_freq, code_last, global_freq, common, 0)
        };

        score(b).cmp(&score(a)).then_with(|| idx_a.cmp(idx_b))
    });

    indexed.into_iter().map(|(_, s)| s).collect()
}

fn predict_continuations(context: &str, limit: usize, state: &State) -> Vec<String> {
    let ctx_chars: Vec<char> = context.chars().filter(|&c| is_cjk(c)).collect();
    if ctx_chars.is_empty() {
        return Vec::new();
    }

    let mut result: Vec<String> = Vec::new();
    let mut seen: HashSet<String> = HashSet::new();

    // 1. User learned phrases first: longest suffix match (3 -> 2 -> 1 chars)
    {
        let mem = state.memory.lock().unwrap();
        let max_suffix = ctx_chars.len().min(3);
        for slen in (1..=max_suffix).rev() {
            let suffix: String = ctx_chars[ctx_chars.len() - slen..].iter().collect();
            if let Ok(hits) = mem.query_continuations(&suffix, limit * 2) {
                for (rest, _freq, _last) in hits {
                    if seen.insert(rest.clone()) {
                        result.push(rest);
                        if result.len() >= limit {
                            return result;
                        }
                    }
                }
            }
        }
    }

    // 2. Starter Traditional Chinese phrases: longest suffix match (3 -> 2 -> 1 chars)
    let max_suffix = ctx_chars.len().min(3);
    for slen in (1..=max_suffix).rev() {
        let suffix: String = ctx_chars[ctx_chars.len() - slen..].iter().collect();
        if let Some(hits) = state.starter.by_prefix.get(&suffix) {
            for rest in hits {
                if seen.insert(rest.clone()) {
                    result.push(rest.clone());
                    if result.len() >= limit {
                        return result;
                    }
                }
            }
        }
    }

    // 3. Fallback: user bigrams for the last char (single next char)
    if result.len() < limit {
        let last_ch = ctx_chars[ctx_chars.len() - 1].to_string();
        let mem = state.memory.lock().unwrap();
        if let Ok(bigrams) = mem.bigram_scores(&last_ch) {
            let mut pairs: Vec<(String, i64, i64)> = bigrams
                .into_iter()
                .map(|(k, (f, t))| (k, f, t))
                .collect();
            pairs.sort_by(|a, b| b.1.cmp(&a.1).then_with(|| b.2.cmp(&a.2)));
            for (next_ch, _, _) in pairs {
                if seen.insert(next_ch.clone()) {
                    result.push(next_ch);
                    if result.len() >= limit {
                        break;
                    }
                }
            }
        }
    }

    result
}

async fn handle_request(line: &str, state: &State) -> Response {
    match serde_json::from_str::<Request>(line) {
        Ok(Request::Query { code }) => {
            let raw: Vec<String> = state
                .engine
                .query(&code)
                .into_iter()
                .map(|c| c.character.to_string())
                .collect();
            Response::ok(rank_candidates(raw, &code, None, state))
        }

        Ok(Request::QueryPrefix { prefix }) => {
            let candidates = state
                .engine
                .query_prefix(&prefix)
                .into_iter()
                .map(|c| c.character.to_string())
                .take(20)
                .collect();
            Response::ok(candidates)
        }

        Ok(Request::QuerySmart { code, prev_char, limit }) => {
            let exact_raw: Vec<String> = state
                .engine
                .query(&code)
                .into_iter()
                .map(|c| c.character.to_string())
                .collect();
            let exact = rank_candidates(exact_raw, &code, prev_char.as_deref(), state);

            // When exact match is empty (or user is mid-code with >=2 keys), also provide smart prefix previews
            let mut prefix_out = Vec::new();
            if exact.is_empty() && code.len() >= 2 {
                let mut seen = HashSet::new();
                let mut raw_prefix: Vec<String> = Vec::new();
                for cand in state.engine.query_prefix(&code) {
                    let s = cand.character.to_string();
                    if is_bmp(&s) && seen.insert(s.clone()) {
                        raw_prefix.push(s);
                        if raw_prefix.len() >= 40 {
                            break;
                        }
                    }
                }
                prefix_out = rank_candidates(raw_prefix, &code, prev_char.as_deref(), state)
                    .into_iter()
                    .take(limit)
                    .collect();
            }

            Response::smart(exact, prefix_out)
        }

        Ok(Request::Predict { context, limit }) => {
            Response::ok(predict_continuations(&context, limit, state))
        }

        Ok(Request::QueryPhrase { prefix, limit }) => {
            match state.memory.lock().unwrap().query_prefix(&prefix, limit) {
                Ok(phrases) => Response::ok(phrases),
                Err(e)      => Response::err(e),
            }
        }

        Ok(Request::Complete { context, limit }) => {
            let memory_hits = predict_continuations(&context, limit, state);

            if memory_hits.len() >= limit || state.completer.is_none() {
                return Response::ok(memory_hits);
            }

            let remaining = limit - memory_hits.len();
            let llm = tokio::time::timeout(
                Duration::from_secs(3),
                state.completer.as_ref().unwrap().complete(&context, remaining),
            )
            .await
            .unwrap_or_else(|_| Ok(vec![]))
            .unwrap_or_default();

            let mut result = memory_hits;
            for s in llm {
                if !result.contains(&s) {
                    result.push(s);
                }
                if result.len() >= limit {
                    break;
                }
            }
            Response::ok(result)
        }

        Ok(Request::RecordPhrase { phrase }) => {
            if let Err(e) = state.memory.lock().unwrap().record(&phrase) {
                return Response::err(e);
            }
            Response::empty()
        }

        Ok(Request::RecordCommit { code, text, context }) => {
            if let Err(e) = state
                .memory
                .lock()
                .unwrap()
                .record_commit(code.as_deref(), &text, &context)
            {
                return Response::err(e);
            }
            Response::empty()
        }

        Err(e) => Response::err(e),
    }
}
