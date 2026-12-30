use async_trait::async_trait;
use thiserror::Error;

#[derive(Error, Debug)]
pub enum CompletionError {
    #[error("HTTP error: {0}")]
    Http(#[from] reqwest::Error),
    #[error("model error: {0}")]
    Model(String),
}

#[async_trait]
pub trait Completer: Send + Sync {
    async fn complete(&self, context: &str, limit: usize) -> Result<Vec<String>, CompletionError>;
}

pub struct OllamaCompleter {
    client: reqwest::Client,
    base_url: String,
    model: String,
}

impl OllamaCompleter {
    pub fn new(base_url: impl Into<String>, model: impl Into<String>) -> Self {
        Self {
            client: reqwest::Client::new(),
            base_url: base_url.into(),
            model: model.into(),
        }
    }
}

#[async_trait]
impl Completer for OllamaCompleter {
    async fn complete(&self, context: &str, _limit: usize) -> Result<Vec<String>, CompletionError> {
        let prompt = format!(
            "繼續以下中文輸入，只回傳最可能的 1-3 句補全，每行一句，不要解釋：\n{context}"
        );

        let res: serde_json::Value = self
            .client
            .post(format!("{}/api/generate", self.base_url))
            .json(&serde_json::json!({
                "model": self.model,
                "prompt": prompt,
                "stream": false,
            }))
            .send()
            .await?
            .json()
            .await?;

        let text = res["response"]
            .as_str()
            .ok_or_else(|| CompletionError::Model("unexpected response format".into()))?;

        Ok(text
            .lines()
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .map(String::from)
            .collect())
    }
}
