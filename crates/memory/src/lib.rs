use rusqlite::{params, Connection, Result as SqlResult};
use std::collections::{HashMap, HashSet};
use thiserror::Error;

#[derive(Error, Debug)]
pub enum MemoryError {
    #[error("database error: {0}")]
    Db(#[from] rusqlite::Error),
}

pub struct MemoryStore {
    conn: Connection,
}

fn now_secs() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs() as i64
}

pub fn is_cjk(ch: char) -> bool {
    let u = ch as u32;
    (0x4E00..=0x9FFF).contains(&u)
        || (0x3400..=0x4DBF).contains(&u)
        || (0x20000..=0x2CEAF).contains(&u)
        || (0xF900..=0xFAFF).contains(&u)
}

pub fn is_cjk_phrase(s: &str) -> bool {
    let mut count = 0usize;
    for ch in s.chars() {
        if !is_cjk(ch) {
            return false;
        }
        count += 1;
    }
    count > 0
}

impl MemoryStore {
    pub fn open(path: &str) -> Result<Self, MemoryError> {
        let conn = Connection::open(path)?;
        let store = Self { conn };
        store.migrate()?;
        Ok(store)
    }

    pub fn open_in_memory() -> Result<Self, MemoryError> {
        let conn = Connection::open_in_memory()?;
        let store = Self { conn };
        store.migrate()?;
        Ok(store)
    }

    fn migrate(&self) -> Result<(), MemoryError> {
        self.conn.execute_batch(
            "CREATE TABLE IF NOT EXISTS phrases (
                id        INTEGER PRIMARY KEY AUTOINCREMENT,
                phrase    TEXT    NOT NULL UNIQUE,
                frequency INTEGER NOT NULL DEFAULT 1,
                last_used INTEGER NOT NULL
            );
            CREATE INDEX IF NOT EXISTS idx_phrases_phrase
                ON phrases (phrase);

            CREATE TABLE IF NOT EXISTS code_choices (
                code      TEXT    NOT NULL,
                ch        TEXT    NOT NULL,
                frequency INTEGER NOT NULL DEFAULT 1,
                last_used INTEGER NOT NULL,
                PRIMARY KEY (code, ch)
            );
            CREATE INDEX IF NOT EXISTS idx_code_choices_code
                ON code_choices (code);

            CREATE TABLE IF NOT EXISTS char_freq (
                ch        TEXT    PRIMARY KEY,
                frequency INTEGER NOT NULL DEFAULT 1,
                last_used INTEGER NOT NULL
            );

            CREATE TABLE IF NOT EXISTS bigrams (
                prev_ch   TEXT    NOT NULL,
                next_ch   TEXT    NOT NULL,
                frequency INTEGER NOT NULL DEFAULT 1,
                last_used INTEGER NOT NULL,
                PRIMARY KEY (prev_ch, next_ch)
            );
            CREATE INDEX IF NOT EXISTS idx_bigrams_prev
                ON bigrams (prev_ch);",
        )?;
        Ok(())
    }

    pub fn record(&self, phrase: &str) -> Result<(), MemoryError> {
        let trimmed = phrase.trim();
        if trimmed.is_empty() || !is_cjk_phrase(trimmed) {
            return Ok(());
        }
        let now = now_secs();
        self.conn.execute(
            "INSERT INTO phrases (phrase, frequency, last_used) VALUES (?1, 1, ?2)
             ON CONFLICT(phrase) DO UPDATE SET
                 frequency = frequency + 1,
                 last_used = ?2",
            params![trimmed, now],
        )?;
        Ok(())
    }

    /// Record a committed character or phrase along with the Cangjie code used
    /// and the immediately preceding CJK context.
    /// Learns:
    ///   1. (code -> text) choice frequency
    ///   2. single-character global frequency
    ///   3. bigram transitions (prev_ch -> next_ch)
    ///   4. sliding 2..=6 char CJK phrases ending at this commit
    pub fn record_commit(
        &self,
        code: Option<&str>,
        text: &str,
        context: &str,
    ) -> Result<(), MemoryError> {
        let text = text.trim();
        if text.is_empty() || !is_cjk_phrase(text) {
            return Ok(());
        }
        let now = now_secs();

        // 1. Code choice (only when typed via a Cangjie code)
        if let Some(c) = code {
            let c = c.trim();
            if !c.is_empty() && c.bytes().all(|b| b.is_ascii_lowercase()) {
                self.conn.execute(
                    "INSERT INTO code_choices (code, ch, frequency, last_used) VALUES (?1, ?2, 1, ?3)
                     ON CONFLICT(code, ch) DO UPDATE SET
                         frequency = frequency + 1,
                         last_used = ?3",
                    params![c, text, now],
                )?;
            }
        }

        // 2. Single-char frequency
        for ch in text.chars() {
            let s = ch.to_string();
            self.conn.execute(
                "INSERT INTO char_freq (ch, frequency, last_used) VALUES (?1, 1, ?2)
                 ON CONFLICT(ch) DO UPDATE SET
                     frequency = frequency + 1,
                     last_used = ?2",
                params![s, now],
            )?;
        }

        // 3. Build trailing CJK window (up to last 12 chars of context + text)
        let mut ctx_chars: Vec<char> = context.chars().filter(|&c| is_cjk(c)).collect();
        if ctx_chars.len() > 12 {
            let start = ctx_chars.len() - 12;
            ctx_chars = ctx_chars[start..].to_vec();
        }
        let new_chars: Vec<char> = text.chars().collect();

        // Record bigram transitions across the boundary and inside text
        let mut combined = ctx_chars.clone();
        let boundary = combined.len();
        combined.extend(&new_chars);

        let bigram_start = boundary.saturating_sub(1);
        for pair in combined[bigram_start..].windows(2) {
            let p = pair[0].to_string();
            let n = pair[1].to_string();
            self.conn.execute(
                "INSERT INTO bigrams (prev_ch, next_ch, frequency, last_used) VALUES (?1, ?2, 1, ?3)
                 ON CONFLICT(prev_ch, next_ch) DO UPDATE SET
                     frequency = frequency + 1,
                     last_used = ?3",
                params![p, n, now],
            )?;
        }

        // 4. Record multi-char phrases (len 2..=6) ending at the end of `combined`
        let total = combined.len();
        let max_len = total.min(6);
        for len in 2..=max_len {
            let phrase: String = combined[total - len..total].iter().collect();
            self.conn.execute(
                "INSERT INTO phrases (phrase, frequency, last_used) VALUES (?1, 1, ?2)
                 ON CONFLICT(phrase) DO UPDATE SET
                     frequency = frequency + 1,
                     last_used = ?2",
                params![phrase, now],
            )?;
        }

        // Also record the committed text itself if multi-char
        if new_chars.len() >= 2 {
            self.record(text)?;
        }

        Ok(())
    }

    /// Return (frequency, last_used) map for all choices previously made for `code`.
    pub fn code_choice_scores(&self, code: &str) -> Result<HashMap<String, (i64, i64)>, MemoryError> {
        let mut stmt = self.conn.prepare(
            "SELECT ch, frequency, last_used FROM code_choices WHERE code = ?1",
        )?;
        let rows = stmt.query_map(params![code], |row| {
            Ok((
                row.get::<_, String>(0)?,
                (row.get::<_, i64>(1)?, row.get::<_, i64>(2)?),
            ))
        })?;
        let mut map = HashMap::new();
        for r in rows {
            let (k, v) = r?;
            map.insert(k, v);
        }
        Ok(map)
    }

    /// Return (frequency, last_used) for all known next chars following `prev_ch`.
    pub fn bigram_scores(&self, prev_ch: &str) -> Result<HashMap<String, (i64, i64)>, MemoryError> {
        let mut stmt = self.conn.prepare(
            "SELECT next_ch, frequency, last_used FROM bigrams WHERE prev_ch = ?1",
        )?;
        let rows = stmt.query_map(params![prev_ch], |row| {
            Ok((
                row.get::<_, String>(0)?,
                (row.get::<_, i64>(1)?, row.get::<_, i64>(2)?),
            ))
        })?;
        let mut map = HashMap::new();
        for r in rows {
            let (k, v) = r?;
            map.insert(k, v);
        }
        Ok(map)
    }

    /// Return frequency map for a batch of candidate characters.
    pub fn char_frequencies(&self, chars: &[String]) -> Result<HashMap<String, i64>, MemoryError> {
        let mut map = HashMap::new();
        if chars.is_empty() {
            return Ok(map);
        }
        let mut stmt = self
            .conn
            .prepare("SELECT frequency FROM char_freq WHERE ch = ?1")?;
        for c in chars {
            if let Ok(freq) = stmt.query_row(params![c], |row| row.get::<_, i64>(0)) {
                map.insert(c.clone(), freq);
            }
        }
        Ok(map)
    }

    /// Query multi-char phrases strictly starting with `prefix` (longer than `prefix`).
    pub fn query_continuations(
        &self,
        prefix: &str,
        limit: usize,
    ) -> Result<Vec<(String, i64, i64)>, MemoryError> {
        if prefix.is_empty() {
            return Ok(Vec::new());
        }
        let pattern = format!("{}%", prefix);
        let mut stmt = self.conn.prepare(
            "SELECT phrase, frequency, last_used FROM phrases
             WHERE phrase LIKE ?1 AND length(phrase) > length(?2)
             ORDER BY frequency DESC, last_used DESC
             LIMIT ?3",
        )?;
        let rows = stmt.query_map(params![pattern, prefix, limit as i64], |row| {
            let phrase: String = row.get(0)?;
            let freq: i64 = row.get(1)?;
            let last: i64 = row.get(2)?;
            Ok((phrase, freq, last))
        })?;

        let mut results = Vec::new();
        let mut seen = HashSet::new();
        for r in rows {
            let (phrase, freq, last) = r?;
            if let Some(rest) = phrase.strip_prefix(prefix) {
                if !rest.is_empty() && seen.insert(rest.to_string()) {
                    results.push((rest.to_string(), freq, last));
                }
            }
        }
        Ok(results)
    }

    pub fn query_prefix(&self, prefix: &str, limit: usize) -> Result<Vec<String>, MemoryError> {
        let pattern = format!("{}%", prefix);
        let mut stmt = self.conn.prepare(
            "SELECT phrase FROM phrases
             WHERE phrase LIKE ?1
             ORDER BY frequency DESC, last_used DESC
             LIMIT ?2",
        )?;
        let rows = stmt.query_map(params![pattern, limit as i64], |row| row.get(0))?;
        rows.collect::<SqlResult<Vec<_>>>().map_err(Into::into)
    }
}
