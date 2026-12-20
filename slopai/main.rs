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
mod https;
mod input;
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

const HELP: &str = "slopai 0.1.0 | OpenCode Go coding assistant
slopai [--ca PEM] [--key-file FILE] models | chat MODEL | ask MODEL \"prompt\"
Chat: /new clears context, /quit exits. The API key is requested with echo off.";

fn answer(data: &[u8]) -> Result<String> {
    let json = json::parse(data).map_err(|_| "invalid reply JSON")?;
    let choice = json
        .get("choices")
        .and_then(Json::as_array)
        .and_then(|a| a.first())
        .ok_or("missing chat choices")?;
    let text = choice
        .get("message")
        .and_then(|m| m.get("content"))
        .and_then(Json::as_str)
        .filter(|s| !s.is_empty())
        .ok_or("model returned no text")?;
    if text.len() > 65536 {
        return Err("answer exceeds 64 KiB");
    }
    Ok(text
        .chars()
        .filter(|c| !c.is_control() || matches!(c, '\n' | '\t'))
        .collect())
}

fn chat(ca: &str, path: Option<&str>, model: &str, once: Option<&str>) -> Result<()> {
    if !valid_model(model) {
        return Err("invalid model id; see slopai models");
    }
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
        let mut body = format!("{{\"model\":\"{model}\",\"stream\":false,\"messages\":[{{\"role\":\"system\",\"content\":\"You are a coding assistant on Slopinux. Explain code and suggest commands. You cannot run commands or read files.\"}}");
        for pair in &turns {
            body.push_str(pair);
        }
        body.push_str(&turn);
        body.push_str("]}");
        let request = input::Secret(https::request(token, &session, &body));
        let reply = answer(&https::exchange(ca, &request.0)?)?;
        outln!("{}", reply).map_err(|_| "output failed")?;
        if once.is_some() {
            return Ok(());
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
    while let [flag, path, rest @ ..] = args {
        match *flag {
            "--ca" => ca = path,
            "--key-file" => file = Some(*path),
            _ => break,
        }
        args = rest;
    }
    match args {
        [] | ["--help"] => outln!("{}", HELP).map_err(|_| "output failed"),
        ["models"] => models(ca),
        ["ask", model, prompt] => chat(ca, file, model, Some(prompt)),
        ["chat", model] => chat(ca, file, model, None),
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
