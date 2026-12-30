use std::collections::HashMap;
use std::path::Path;
use thiserror::Error;

#[derive(Error, Debug)]
pub enum TableError {
    #[error("IO error: {0}")]
    Io(#[from] std::io::Error),
    #[error("parse error on line {line}: {message}")]
    Parse { line: usize, message: String },
}

pub struct CodeTable {
    entries: HashMap<String, Vec<char>>,
}

impl CodeTable {
    pub fn load(data: &str) -> Result<Self, TableError> {
        let mut entries: HashMap<String, Vec<char>> = HashMap::new();

        for (i, line) in data.lines().enumerate() {
            // Trim only ASCII whitespace so Unicode chars like U+3000 (全形空格) are preserved.
            let line = line.trim_matches(|c: char| c.is_ascii_whitespace());
            if line.is_empty() || line.starts_with('#') {
                continue;
            }

            let mut parts = line.splitn(2, ' ');
            let code = parts.next().ok_or_else(|| TableError::Parse {
                line: i + 1,
                message: "missing code".into(),
            })?;
            let chars_str = parts.next().ok_or_else(|| TableError::Parse {
                line: i + 1,
                message: "missing characters".into(),
            })?;

            // Split on ASCII space only so Unicode-whitespace chars (e.g. U+3000) stay intact.
            let chars: Vec<char> = chars_str
                .split(' ')
                .filter(|s| !s.is_empty())
                .flat_map(|s| s.chars())
                .collect();

            entries.entry(code.to_string()).or_default().extend(chars);
        }

        Ok(Self { entries })
    }

    pub fn load_file(path: &Path) -> Result<Self, TableError> {
        let data = std::fs::read_to_string(path)?;
        Self::load(&data)
    }

    pub fn lookup(&self, code: &str) -> &[char] {
        self.entries.get(code).map(Vec::as_slice).unwrap_or(&[])
    }

    /// Returns all entries whose code starts with `prefix`, sorted by code length.
    pub fn lookup_prefix(&self, prefix: &str) -> Vec<(&str, &[char])> {
        let mut results: Vec<_> = self.entries
            .iter()
            .filter(|(k, _)| k.starts_with(prefix))
            .map(|(k, v)| (k.as_str(), v.as_slice()))
            .collect();
        results.sort_by_key(|(code, _)| code.len());
        results
    }

    pub fn len(&self) -> usize {
        self.entries.len()
    }

    pub fn is_empty(&self) -> bool {
        self.entries.is_empty()
    }
}
