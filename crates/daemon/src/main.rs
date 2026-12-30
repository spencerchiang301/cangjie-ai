use std::collections::{HashMap, HashSet};
use std::path::PathBuf;
use std::sync::{Arc, Mutex};
use std::time::Duration;

use anyhow::Result;
use cangjie_core::{engine::Engine, table::CodeTable};
use cangjie_llm::{Completer, OllamaCompleter};
use cangjie_memory::{is_cjk, MemoryStore};
use serde::{Deserialize, Serialize};
use tokio::io::{AsyncBufReadExt, AsyncWriteExt, BufReader};
use tokio::net::{UnixListener, UnixStream};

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

#[tokio::main]
async fn main() -> Result<()> {
    let table_path = std::env::var("CANGJIE_TABLE")
        .map(PathBuf::from)
        .unwrap_or_else(|_| PathBuf::from("data/cangjie5.txt"));

    let phrases_path = std::env::var("CANGJIE_PHRASES")
        .map(PathBuf::from)
        .unwrap_or_else(|_| {
            table_path
                .parent()
                .map(|p| p.join("phrases_zh_hant.txt"))
                .unwrap_or_else(|| PathBuf::from("data/phrases_zh_hant.txt"))
        });

    let db_path = std::env::var("CANGJIE_DB")
        .unwrap_or_else(|_| "data/memory.db".to_string());

    let table = CodeTable::load_file(&table_path)?;
    eprintln!("載入碼表：{} 個條目", table.len());

    let starter = StarterPhrases::load_file(&phrases_path);
    eprintln!(
        "載入繁中常用詞庫：{} 個前綴索引、{} 個雙字搭配",
        starter.by_prefix.len(),
        starter.bigrams.len()
    );

    let memory = MemoryStore::open(&db_path)?;
    eprintln!("記憶資料庫：{db_path}");

    // LLM completer is optional — only enabled when CANGJIE_OLLAMA_URL is set.
    let completer: Option<Box<dyn Completer>> = std::env::var("CANGJIE_OLLAMA_URL").ok().map(|url| {
        let model = std::env::var("CANGJIE_OLLAMA_MODEL")
            .unwrap_or_else(|_| "qwen2.5:3b".to_string());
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

    let socket_path = std::env::var("CANGJIE_SOCKET")
        .unwrap_or_else(|_| "/tmp/cangjie-ai.sock".to_string());

    let _ = std::fs::remove_file(&socket_path);
    let listener = UnixListener::bind(&socket_path)?;
    eprintln!("cangjie-daemon 監聽中：{socket_path}");

    loop {
        let (stream, _) = listener.accept().await?;
        let state = state.clone();
        tokio::spawn(handle_connection(stream, state));
    }
}

async fn handle_connection(stream: UnixStream, state: Arc<State>) {
    let (reader, mut writer) = stream.into_split();
    let mut lines = BufReader::new(reader).lines();

    while let Ok(Some(line)) = lines.next_line().await {
        let response = handle_request(&line, &state).await;
        let mut json = serde_json::to_string(&response).unwrap();
        json.push('\n');
        if writer.write_all(json.as_bytes()).await.is_err() {
            break;
        }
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
