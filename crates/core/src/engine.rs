use crate::candidate::Candidate;
use crate::table::CodeTable;

pub struct Engine {
    table: CodeTable,
}

impl Engine {
    pub fn new(table: CodeTable) -> Self {
        Self { table }
    }

    pub fn query(&self, code: &str) -> Vec<Candidate> {
        self.table
            .lookup(code)
            .iter()
            .map(|&ch| Candidate::new(ch, code))
            .collect()
    }

    /// Returns candidates for all codes that start with `partial_code`,
    /// shortest codes first so the most specific match comes last.
    pub fn query_prefix(&self, partial_code: &str) -> Vec<Candidate> {
        self.table
            .lookup_prefix(partial_code)
            .into_iter()
            .flat_map(|(code, chars)| chars.iter().map(move |&ch| Candidate::new(ch, code)))
            .collect()
    }
}
