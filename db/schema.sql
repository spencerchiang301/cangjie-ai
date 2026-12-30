-- 使用者輸入的完整語句記憶
CREATE TABLE IF NOT EXISTS phrases (
    id        INTEGER PRIMARY KEY AUTOINCREMENT,
    phrase    TEXT    NOT NULL UNIQUE,
    frequency INTEGER NOT NULL DEFAULT 1,
    last_used INTEGER NOT NULL  -- Unix timestamp (seconds)
);

CREATE INDEX IF NOT EXISTS idx_phrases_phrase    ON phrases (phrase);
CREATE INDEX IF NOT EXISTS idx_phrases_frequency ON phrases (frequency DESC);
