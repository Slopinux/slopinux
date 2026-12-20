#![no_std]
#![no_main]

extern crate alloc;
use alloc::{format, string::String, vec::Vec};
use core::str;
use sloplibc::{errln, outln};
use spam::{
    fs,
    json::{self, Json},
};
mod agent;
mod https;
mod input;
mod shell;
type Result<T> = core::result::Result<T, &'static str>;
sloplibc::entry!(main_ai);

fn valid_model(model: &str) -> bool {
    (1..=128).contains(&model.len())
        && model
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"._-".contains(&b))
}

fn models(ca: &str) -> Result<()> {
    let data = https::exchange(ca, &https::request("", "", ""))?;
    let list = json::parse(&data).map_err(|_| "invalid models JSON")?;
    let mut found = false;
    for item in list
        .get("data")
        .and_then(Json::as_array)
        .ok_or("missing models")?
    {
        if item.get("type").and_then(Json::as_str) == Some("chat") {
            if let Some(id) = item
                .get("id")
                .and_then(Json::as_str)
                .filter(|s| valid_model(s))
            {
                outln!("{}", id).map_err(|_| "output failed")?;
                found = true;
            }
        }
    }
    if found {
        Ok(())
    } else {
        Err("no chat models found")
    }
}

const HELP: &str = "slopai 0.3.0 | OpenCode Go coding assistant
slopai [--ca PEM] [--key-file FILE] models | chat MODEL | agent MODEL [--yolo] | ask MODEL \"prompt\"
Agent: up to 32 tool calls per prompt. --yolo automatically executes and shares results.
Chat: /new clears context, /quit exits. The API key is requested with echo off.";

#[derive(Clone, Copy, PartialEq)]
enum Mode {
    Chat,
    Confirm,
    Yolo,
}

fn message(json: &Json) -> Result<&Json> {
    json.get("choices")
        .and_then(Json::as_array)
        .and_then(|a| a.first())
        .and_then(|c| c.get("message"))
        .ok_or("missing chat message")
}

fn answer(msg: &Json) -> Result<String> {
    let text = msg
        .get("content")
        .and_then(Json::as_str)
        .filter(|s| !s.is_empty())
        .ok_or("model returned no text")?;
    if text.len() > 65536 {
        return Err("answer exceeds 64 KiB");
    }
    Ok(text
        .chars()
        .filter(|c| !spam::display::unsafe_char(*c) || matches!(c, '\n' | '\t'))
        .collect())
}

fn chat(ca: &str, path: Option<&str>, model: &str, once: Option<&str>, mode: Mode) -> Result<()> {
    if !valid_model(model) {
        return Err("invalid model id; see slopai models");
    }
    let tools = mode != Mode::Chat;
    match mode {
        Mode::Yolo => errln!(
            "YOLO: automatically running tools as uid {} and sending results to Go.",
            fs::uid()
        ),
        Mode::Confirm => {
            input::require_terminal()?;
            errln!(
                "Agent: local commands run as uid {} and can change files. Only 'yes' approves.",
                fs::uid()
            )
        }
        Mode::Chat => Ok(()),
    }
    .map_err(|_| "output failed")?;
    let key = input::key(path)?;
    let token = str::from_utf8(&key.0).map_err(|_| "invalid key")?;
    let mut session = fs::random_name("slopai-").map_err(|_| "no randomness")?;
    let mut turns = alloc::collections::VecDeque::<String>::new();
    loop {
        let line;
        let prompt = if let Some(text) = once {
            text
        } else {
            line = match input::prompt()? {
                Some(s) => s,
                None => return Ok(()),
            };
            match line.trim() {
                "/quit" => return Ok(()),
                "/new" => {
                    turns.clear();
                    session = fs::random_name("slopai-").map_err(|_| "no randomness")?;
                    continue;
                }
                "" => continue,
                text => text,
            }
        };
        if prompt.trim().is_empty() || prompt.len() > 16384 {
            return Err("expected 1-16384 prompt bytes");
        }
        let mut turn = String::from(",{\"role\":\"user\",\"content\":");
        json::write_string(&mut turn, prompt);
        turn.push('}');
        let user_len = turn.len();
        let mut prefix = String::from("{\"role\":\"system\",\"content\":");
        json::write_string(
            &mut prefix,
            if tools {
                agent::SYSTEM
            } else {
                "You are a coding assistant on Slopinux. Explain code and suggest commands. You cannot run commands or read files."
            },
        );
        prefix.push('}');
        for pair in &turns {
            prefix.push_str(pair);
        }
        let mut remaining = agent::MAX_CALLS;
        let reply = loop {
            let final_round = tools && (remaining == 0 || turn.len() >= 256 * 1024);
            let schema = if tools && !final_round {
                agent::TOOLS
            } else {
                ""
            };
            let finish = if final_round {
                errln!("Tool limit reached. Requesting a final answer.")
                    .map_err(|_| "output failed")?;
                r#",{"role":"user","content":"Tool budget exhausted. In the language of my original question, summarize the results and any unfinished work without calling tools."}"#
            } else {
                ""
            };
            let body = format!("{{\"model\":\"{model}\",\"stream\":false{schema},\"messages\":[{prefix}{turn}{finish}]}}");
            let request = input::Secret(https::request(token, &session, &body));
            let response = https::exchange(ca, &request.0)
                .and_then(|bytes| json::parse(&bytes).map_err(|_| "invalid reply JSON"));
            if final_round {
                match response
                    .as_ref()
                    .map_err(|e| *e)
                    .and_then(message)
                    .and_then(answer)
                {
                    Ok(summary) => break summary,
                    Err(e) => {
                        errln!("slopai: final answer unavailable: {e}")
                            .map_err(|_| "output failed")?;
                        break String::from(
                            "Tool limit reached. Send another message to continue.",
                        );
                    }
                }
            }
            let json = response?;
            let msg = message(&json)?;
            let calls = msg
                .get("tool_calls")
                .and_then(Json::as_array)
                .unwrap_or_default();
            if tools && !calls.is_empty() {
                // Never execute part of a batch that does not fit the remaining budget.
                if calls.len() <= remaining {
                    agent::step(msg, calls, &mut turn, token, mode == Mode::Yolo)?;
                }
                remaining = remaining.saturating_sub(calls.len());
                continue;
            }
            break answer(msg)?;
        };
        outln!("{}", reply).map_err(|_| "output failed")?;
        if once.is_some() {
            return Ok(());
        }
        if turn.len() + reply.len() > 120 * 1024 {
            turn.truncate(user_len);
        }
        turn.push_str(",{\"role\":\"assistant\",\"content\":");
        json::write_string(&mut turn, &reply);
        turn.push('}');
        turns.push_back(turn);
        while turns.len() > 8 || turns.iter().map(String::len).sum::<usize>() > 128 * 1024 {
            turns.pop_front();
        }
    }
}

fn run(args: sloplibc::args::Args) -> Result<()> {
    let words = args
        .skip(1)
        .map(|s| str::from_utf8(s).map_err(|_| "invalid UTF-8"))
        .collect::<Result<Vec<_>>>()?;
    let mut args = words.as_slice();
    let mut ca = "/etc/slopai.pem";
    let mut file = None;
    let mut yolo = false;
    while let [flag, path, rest @ ..] = args {
        match *flag {
            "--yolo" if !yolo => {
                yolo = true;
                args = &args[1..];
                continue;
            }
            "--ca" => ca = path,
            "--key-file" => file = Some(*path),
            _ => break,
        }
        args = rest;
    }
    match args {
        [] | ["--help"] => outln!("{}", HELP).map_err(|_| "output failed"),
        ["agent", "--yolo"] | ["agent", "--yolo", "--yolo"] => Err("--yolo requires agent MODEL"),
        ["agent", model] => chat(
            ca,
            file,
            model,
            None,
            if yolo { Mode::Yolo } else { Mode::Confirm },
        ),
        ["agent", model, "--yolo"] | ["agent", "--yolo", model] if !yolo => {
            chat(ca, file, model, None, Mode::Yolo)
        }
        _ if yolo => Err("--yolo requires agent MODEL"),
        ["models"] => models(ca),
        ["ask", model, prompt] => chat(ca, file, model, Some(prompt), Mode::Chat),
        ["chat", model] => chat(ca, file, model, None, Mode::Chat),
        _ => Err(HELP),
    }
}

fn main_ai(args: sloplibc::args::Args) -> i32 {
    match run(args) {
        Ok(()) => 0,
        Err(e) => {
            let _ = errln!("slopai: {}", e);
            1
        }
    }
}
