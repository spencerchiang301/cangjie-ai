use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Candidate {
    pub character: char,
    pub code: String,
}

impl Candidate {
    pub fn new(character: char, code: impl Into<String>) -> Self {
        Self { character, code: code.into() }
    }
}
