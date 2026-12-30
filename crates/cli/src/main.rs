use cangjie_core::{engine::Engine, table::CodeTable};
use crossterm::{
    cursor,
    event::{self, Event, KeyCode, KeyEvent, KeyModifiers},
    execute, queue,
    style::{Color, Print, ResetColor, SetForegroundColor},
    terminal::{self, ClearType},
};
use std::io::{stdout, Write};
use std::path::PathBuf;

const MAX_CANDIDATES: usize = 9;
const PROMPT: &str = "倉頡 > ";

fn main() -> anyhow::Result<()> {
    let table_path = std::env::args()
        .nth(1)
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("data/cangjie5.txt"));

    let table = CodeTable::load_file(&table_path)?;
    let engine = Engine::new(table);

    let mut out = stdout();
    terminal::enable_raw_mode()?;

    // Reserve two lines: prompt line + candidate line
    execute!(out, Print("\n\n"), cursor::MoveUp(2))?;

    let mut buffer = String::new();
    let mut committed: Vec<String> = Vec::new();

    loop {
        render(&mut out, &buffer, &committed, &engine)?;

        match event::read()? {
            Event::Key(KeyEvent { code: KeyCode::Char('c'), modifiers: KeyModifiers::CONTROL, .. })
            | Event::Key(KeyEvent { code: KeyCode::Char('d'), modifiers: KeyModifiers::CONTROL, .. }) => {
                break;
            }

            Event::Key(KeyEvent { code: KeyCode::Esc, .. }) => {
                buffer.clear();
            }

            Event::Key(KeyEvent { code: KeyCode::Backspace, .. }) => {
                buffer.pop();
            }

            // Enter or Space: commit first candidate
            Event::Key(KeyEvent { code: KeyCode::Enter, .. })
            | Event::Key(KeyEvent { code: KeyCode::Char(' '), .. }) => {
                if let Some(first) = best_candidates(&engine, &buffer).into_iter().next() {
                    committed.push(first);
                    buffer.clear();
                }
            }

            // Number keys 1–9: pick nth candidate
            Event::Key(KeyEvent { code: KeyCode::Char(n), .. }) if n.is_ascii_digit() && n != '0' => {
                let idx = (n as usize) - ('1' as usize);
                let cands = best_candidates(&engine, &buffer);
                if let Some(chosen) = cands.get(idx) {
                    committed.push(chosen.clone());
                    buffer.clear();
                }
            }

            // Letter a–z: add to buffer
            Event::Key(KeyEvent { code: KeyCode::Char(c), modifiers: KeyModifiers::NONE, .. })
            | Event::Key(KeyEvent { code: KeyCode::Char(c), modifiers: KeyModifiers::SHIFT, .. })
                if c.is_ascii_alphabetic() =>
            {
                buffer.push(c.to_ascii_lowercase());
            }

            _ => {}
        }
    }

    // Clean up: leave terminal in a sane state
    terminal::disable_raw_mode()?;
    execute!(out, cursor::MoveToColumn(0), terminal::Clear(ClearType::CurrentLine), Print("\n"))?;

    if !committed.is_empty() {
        println!("輸出：{}", committed.join(""));
    }

    Ok(())
}

fn render(out: &mut impl Write, buffer: &str, committed: &[String], engine: &Engine) -> anyhow::Result<()> {
    // --- Line 1: prompt + committed text + current buffer ---
    queue!(
        out,
        cursor::MoveToColumn(0),
        terminal::Clear(ClearType::CurrentLine),
        SetForegroundColor(Color::DarkGrey),
        Print(PROMPT),
        ResetColor,
        SetForegroundColor(Color::Green),
        Print(committed.join("")),
        ResetColor,
        SetForegroundColor(Color::Yellow),
        Print(buffer),
        ResetColor,
    )?;

    // --- Line 2: numbered candidates ---
    queue!(
        out,
        Print("\n"),
        cursor::MoveToColumn(0),
        terminal::Clear(ClearType::CurrentLine),
    )?;

    if !buffer.is_empty() {
        let cands = best_candidates(engine, buffer);
        if cands.is_empty() {
            queue!(out, SetForegroundColor(Color::DarkRed), Print("（無符合）"), ResetColor)?;
        } else {
            for (i, c) in cands.iter().enumerate() {
                queue!(
                    out,
                    SetForegroundColor(Color::DarkCyan),
                    Print(format!("{}.", i + 1)),
                    ResetColor,
                    Print(c),
                    Print("  "),
                )?;
            }
        }
    } else {
        queue!(out, SetForegroundColor(Color::DarkGrey), Print("（a-z 輸入碼，Enter 確認，Esc 清除，^C 離開）"), ResetColor)?;
    }

    // Move cursor back to end of prompt line
    queue!(out, cursor::MoveUp(1), cursor::MoveToColumn(0))?;
    let col = (PROMPT.len() + committed.join("").chars().count() + buffer.len()) as u16;
    queue!(out, cursor::MoveToColumn(col))?;

    out.flush()?;
    Ok(())
}

fn best_candidates(engine: &Engine, buffer: &str) -> Vec<String> {
    let exact: Vec<String> = engine.query(buffer)
        .into_iter()
        .map(|c| c.character.to_string())
        .take(MAX_CANDIDATES)
        .collect();

    if !exact.is_empty() {
        return exact;
    }

    engine.query_prefix(buffer)
        .into_iter()
        .map(|c| c.character.to_string())
        .take(MAX_CANDIDATES)
        .collect()
}
