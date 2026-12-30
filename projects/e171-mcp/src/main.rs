//! On-device MCP JSON-RPC 2.0 server for Huawei E171 (`armv5te-unknown-linux-gnueabi`).
//!
//! Supports:
//!   --mode line  (default) newline-delimited JSON-RPC 2.0 over stdin/stdout
//!   --mode cobs  COBS(json || CRC16-CCITT_BE) || 0x00 via `e171-sidecar-proto`
mod json;

use e171_sidecar_proto::{chunks64, crc16_ccitt, decode_frame, encode_frame};
use json::{extract_object_field, extract_raw_field, extract_string_field, json_str};
use std::fs;
use std::io::{self, BufRead, Read, Write};
use std::process::Command;

const MAX_OUTPUT: usize = 8192;

fn trunc(mut s: String) -> String {
    if s.len() > MAX_OUTPUT {
        s.truncate(MAX_OUTPUT);
        s.push_str("\n...(truncated)");
    }
    s
}

fn read_dir_names(path: &str) -> String {
    match fs::read_dir(path) {
        Ok(rd) => {
            let mut names: Vec<String> = rd
                .filter_map(|e| e.ok().and_then(|d| d.file_name().into_string().ok()))
                .collect();
            names.sort();
            if names.is_empty() {
                format!("{}: (empty)\n", path)
            } else {
                format!("{}: {}\n", path, names.join(", "))
            }
        }
        Err(_) => format!("{}: (absent)\n", path),
    }
}

fn state_text() -> String {
    let mem = fs::read_to_string("/proc/meminfo").unwrap_or_default();
    let mem_top: String = mem.lines().take(3).collect::<Vec<_>>().join("; ");
    let up = fs::read_to_string("/proc/uptime").unwrap_or_default();
    let align = fs::read_to_string("/proc/cpu/alignment")
        .unwrap_or_default()
        .lines()
        .find(|l| l.starts_with("User faults:"))
        .unwrap_or("")
        .to_string();
    format!(
        "arch={} os=Linux-6.1.119 uptime={} mem=[{}] align=[{}]",
        std::env::consts::ARCH,
        up.trim(),
        mem_top,
        align.trim()
    )
}

fn run_cmd(prog: &str, args: &[&str]) -> Result<String, String> {
    let out = Command::new(prog)
        .args(args)
        .output()
        .map_err(|e| format!("exec {} failed: {}", prog, e))?;
    let mut text = String::from_utf8_lossy(&out.stdout).into_owned();
    let err = String::from_utf8_lossy(&out.stderr);
    if !err.is_empty() {
        if !text.is_empty() && !text.ends_with('\n') {
            text.push('\n');
        }
        text.push_str(&err);
    }
    if text.is_empty() {
        text = "(empty)".to_string();
    }
    if out.status.success() {
        Ok(trunc(text))
    } else {
        Err(trunc(format!("[exit={:?}]\n{}", out.status.code(), text)))
    }
}

fn call_tool(name: &str, args_obj: &str) -> Result<String, String> {
    match name {
        "e171_info" => Ok(state_text()),
        "e171_list" => {
            let mut s = String::new();
            for p in ["/runtimes", "/apps", "/tmp", "/mnt/apps"] {
                s.push_str(&read_dir_names(p));
            }
            Ok(s)
        }
        "proto_crc16" => {
            let text = extract_string_field(args_obj, "text")
                .ok_or_else(|| "missing string arg 'text'".to_string())?;
            Ok(format!("0x{:04x}", crc16_ccitt(text.as_bytes())))
        }
        "proto_encode" => {
            let text = extract_string_field(args_obj, "text")
                .ok_or_else(|| "missing string arg 'text'".to_string())?;
            let mut wire = vec![0u8; text.len() + text.len() / 254 + 8];
            let wlen = encode_frame(text.as_bytes(), &mut wire)
                .map_err(|e| format!("encode_frame: {:?}", e))?;
            let hex: String = wire[..wlen].iter().map(|b| format!("{:02x}", b)).collect();
            Ok(format!("len={} chunks={} hex={}", wlen, chunks64(&wire[..wlen]).count(), hex))
        }
        "py_eval" => {
            let code = extract_string_field(args_obj, "code")
                .ok_or_else(|| "missing string arg 'code'".to_string())?;
            run_cmd("/bin/micropython", &["-c", &code])
        }
        "java_run" => {
            let cls = extract_string_field(args_obj, "class")
                .ok_or_else(|| "missing string arg 'class'".to_string())?;
            if cls.is_empty() || cls.contains('/') || cls.contains('\\') || cls.contains("..") {
                return Err("invalid Java class name".to_string());
            }
            run_cmd("/runtimes/e171-jvm", &["/runtimes/jvm-lib/", &cls])
        }
        "dsp_fft" => run_cmd("/runtimes/kissfft-q15", &[]),
        "sh_run" => {
            let cmd = extract_string_field(args_obj, "cmd")
                .ok_or_else(|| "missing string arg 'cmd'".to_string())?;
            run_cmd("/mnt/bin/sh", &["-c", &cmd])
        }
        "tool_route" => {
            let q = extract_string_field(args_obj, "query")
                .ok_or_else(|| "missing string arg 'query'".to_string())?;
            run_cmd("/bin/e171-router", &["/apps/router.bin", &q])
        }
        "card_lookup" => {
            let action = extract_string_field(args_obj, "action")
                .ok_or_else(|| "missing string arg 'action'".to_string())?;
            let path = if std::path::Path::new("/mnt/cards.bin").exists() {
                "/mnt/cards.bin"
            } else {
                "/apps/cards.bin"
            };
            run_cmd("/bin/e171-card", &[path, &action])
        }
        "tool_gen" => {
            let q = extract_string_field(args_obj, "query")
                .ok_or_else(|| "missing string arg 'query'".to_string())?;
            run_cmd("/bin/e171-moe", &["--gen", "/apps/model_bitnet5_loop2.bin", "-", "/apps/tok.bin", &q, "44"])
        }
        "dsp_anomaly" => {
            if let Some(feats) = extract_string_field(args_obj, "features") {
                run_cmd("/runtimes/e171-anomaly", &["/apps/anomaly.bin", &feats])
            } else {
                run_cmd("/runtimes/e171-anomaly", &["--bench", "/apps/anomaly.bin", "500"])
            }
        }
        "enc_embed" => {
            let ids = extract_string_field(args_obj, "ids")
                .ok_or_else(|| "missing string arg 'ids'".to_string())?;
            if !ids.bytes().all(|b| b.is_ascii_digit() || b == b',') {
                return Err("ids must be comma-separated uint32".to_string());
            }
            let emb = if std::path::Path::new("/mnt/edgecoder.emb").exists() {
                "/mnt/edgecoder.emb"
            } else if std::path::Path::new("/apps/edgecoder.emb").exists() {
                "/apps/edgecoder.emb"
            } else {
                "-"
            };
            run_cmd("/runtimes/e171-edgecoder", &["--embed", "/apps/edgecoder.bin", emb, &ids])
        }
        _ => Err(format!("unknown tool: {}", name)),
    }
}

const TOOLS_JSON: &str = concat!(
    r#"{"tools":["#,
    r#"{"name":"e171_info","description":"Return E171 arch, uptime, memory, and alignment counters","inputSchema":{"type":"object","properties":{}}},"#,
    r#"{"name":"e171_list","description":"List files under /runtimes, /apps, /tmp, and /mnt/apps","inputSchema":{"type":"object","properties":{}}},"#,
    r#"{"name":"proto_crc16","description":"Compute CRC16-CCITT via shared e171-sidecar-proto","inputSchema":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]}},"#,
    r#"{"name":"proto_encode","description":"Encode payload with COBS+CRC16-CCITT framing via e171-sidecar-proto","inputSchema":{"type":"object","properties":{"text":{"type":"string"}},"required":["text"]}},"#,
    r#"{"name":"py_eval","description":"Execute MicroPython snippet via /bin/micropython -c","inputSchema":{"type":"object","properties":{"code":{"type":"string"}},"required":["code"]}},"#,
    r#"{"name":"java_run","description":"Run a Java 8 class from /runtimes/jvm-lib/ via mini_jvm","inputSchema":{"type":"object","properties":{"class":{"type":"string"}},"required":["class"]}},"#,
    r#"{"name":"dsp_fft","description":"Run ARMv5TE fixed-point Q15 256-pt kissfft benchmark (/runtimes/kissfft-q15)","inputSchema":{"type":"object","properties":{}}},"#,
    r#"{"name":"sh_run","description":"Run a BusyBox shell command via /mnt/bin/sh -c","inputSchema":{"type":"object","properties":{"cmd":{"type":"string"}},"required":["cmd"]}},"#,
    r#"{"name":"tool_route","description":"Route RU/EN query via Level-1 char n-gram Q15 router (56 A-Parser methods)","inputSchema":{"type":"object","properties":{"query":{"type":"string"}},"required":["query"]}},"#,
    r#"{"name":"card_lookup","description":"Read OpenAPI 3.1.0 card for an A-Parser method via ECDX pread()","inputSchema":{"type":"object","properties":{"action":{"type":"string"}},"required":["action"]}},"#,
    r#"{"name":"tool_gen","description":"Generate A-Parser JSON tool-call via Level-2 bitnet5 loop2 MoE","inputSchema":{"type":"object","properties":{"query":{"type":"string"}},"required":["query"]}},"#,
    r#"{"name":"dsp_anomaly","description":"Classify Q15 spectral/telemetry frame (or run 500-iter bench) via ARMv5TE MLP","inputSchema":{"type":"object","properties":{"features":{"type":"string"}}}},"#,
    r#"{"name":"enc_embed","description":"Run EdgeCoder DeBERTa-v2 encoder on host-tokenized comma-separated IDs","inputSchema":{"type":"object","properties":{"ids":{"type":"string"}},"required":["ids"]}}"#,
    r#"]}"#
);

const RESOURCES_JSON: &str = concat!(
    r#"{"resources":["#,
    r#"{"uri":"e171://state","name":"E171 runtime state","mimeType":"text/plain"},"#,
    r#"{"uri":"e171://runtimes","name":"Installed runtimes and apps","mimeType":"text/plain"}"#,
    r#"]}"#
);

fn rpc_ok(id: &str, result_json: &str) -> String {
    format!("{{\"jsonrpc\":\"2.0\",\"id\":{},\"result\":{}}}", id, result_json)
}

fn rpc_err(id: &str, code: i32, msg: &str) -> String {
    format!(
        "{{\"jsonrpc\":\"2.0\",\"id\":{},\"error\":{{\"code\":{},\"message\":{}}}}}",
        id, code, json_str(msg)
    )
}

fn handle_request(req: &str) -> Option<String> {
    let method = match extract_string_field(req, "method") {
        Some(m) => m,
        None => return Some(rpc_err("null", -32600, "missing method")),
    };
    let id = extract_raw_field(req, "id");
    if method == "notifications/initialized" || id.is_none() {
        return None;
    }
    let id = id.unwrap();
    let params = extract_object_field(req, "params").unwrap_or("{}");
    let resp = match method.as_str() {
        "initialize" => rpc_ok(
            id,
            r#"{"protocolVersion":"2024-11-05","capabilities":{"tools":{},"resources":{}},"serverInfo":{"name":"e171-mcp","version":"0.1.0"}}"#,
        ),
        "ping" => rpc_ok(id, "{}"),
        "tools/list" => rpc_ok(id, TOOLS_JSON),
        "resources/list" => rpc_ok(id, RESOURCES_JSON),
        "resources/read" => match extract_string_field(params, "uri").as_deref() {
            Some("e171://state") => rpc_ok(
                id,
                &format!(
                    "{{\"contents\":[{{\"uri\":\"e171://state\",\"mimeType\":\"text/plain\",\"text\":{}}}]}}",
                    json_str(&state_text())
                ),
            ),
            Some("e171://runtimes") => {
                let txt = format!("{}{}", read_dir_names("/runtimes"), read_dir_names("/apps"));
                rpc_ok(
                    id,
                    &format!(
                        "{{\"contents\":[{{\"uri\":\"e171://runtimes\",\"mimeType\":\"text/plain\",\"text\":{}}}]}}",
                        json_str(&txt)
                    ),
                )
            }
            Some(u) => rpc_err(id, -32002, &format!("resource not found: {}", u)),
            None => rpc_err(id, -32602, "missing uri"),
        },
        "tools/call" => {
            let name = match extract_string_field(params, "name") {
                Some(n) => n,
                None => return Some(rpc_err(id, -32602, "missing tool name")),
            };
            let args = extract_object_field(params, "arguments").unwrap_or("{}");
            match call_tool(&name, args) {
                Ok(text) => rpc_ok(
                    id,
                    &format!("{{\"content\":[{{\"type\":\"text\",\"text\":{}}}],\"isError\":false}}", json_str(&text)),
                ),
                Err(msg) => rpc_ok(
                    id,
                    &format!("{{\"content\":[{{\"type\":\"text\",\"text\":{}}}],\"isError\":true}}", json_str(&msg)),
                ),
            }
        }
        other => rpc_err(id, -32601, &format!("method not found: {}", other)),
    };
    Some(resp)
}

fn serve_cobs() -> io::Result<()> {
    let stdin = io::stdin();
    let mut stdout = io::stdout();
    let mut frame = Vec::new();
    let mut byte = [0u8; 1];
    let mut dec = vec![0u8; 16384];
    let mut wire = vec![0u8; 16600];
    while stdin.lock().read(&mut byte)? > 0 {
        if byte[0] != 0x00 {
            if frame.len() < 16600 {
                frame.push(byte[0]);
            }
            continue;
        }
        if frame.is_empty() {
            continue;
        }
        let resp = match decode_frame(&frame, &mut dec) {
            Ok(n) => match core::str::from_utf8(&dec[..n]) {
                Ok(s) => handle_request(s),
                Err(_) => Some(rpc_err("null", -32700, "invalid utf-8")),
            },
            Err(e) => Some(rpc_err("null", -32700, &format!("cobs/crc: {:?}", e))),
        };
        frame.clear();
        if let Some(r) = resp {
            if let Ok(wlen) = encode_frame(r.as_bytes(), &mut wire) {
                stdout.write_all(&wire[..wlen])?;
                stdout.flush()?;
            }
        }
    }
    Ok(())
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let cobs = args.windows(2).any(|w| w[0] == "--mode" && w[1] == "cobs");
    if cobs {
        let _ = serve_cobs();
        return;
    }
    let stdin = io::stdin();
    let mut stdout = io::stdout();
    for line in stdin.lock().lines().flatten() {
        let line = line.trim();
        if line.is_empty() {
            continue;
        }
        if let Some(resp) = handle_request(line) {
            let _ = writeln!(stdout, "{}", resp);
            let _ = stdout.flush();
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mcp_handshake_and_tools() {
        let init = handle_request(r#"{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}"#).unwrap();
        assert!(init.contains("\"protocolVersion\":\"2024-11-05\""));
        assert!(init.contains("\"name\":\"e171-mcp\""));
        assert!(handle_request(r#"{"jsonrpc":"2.0","method":"notifications/initialized"}"#).is_none());
        let tl = handle_request(r#"{"jsonrpc":"2.0","id":2,"method":"tools/list"}"#).unwrap();
        assert!(!tl.contains('\n'));
        assert!(tl.contains("\"proto_crc16\""));
        assert!(tl.contains("\"java_run\""));
        assert!(tl.contains("\"dsp_fft\""));
        let rl = handle_request(r#"{"jsonrpc":"2.0","id":3,"method":"resources/list"}"#).unwrap();
        assert!(rl.contains("\"e171://state\""));
    }

    #[test]
    fn proto_tools_and_errors() {
        let r = handle_request(
            r#"{"jsonrpc":"2.0","id":"abc","method":"tools/call","params":{"name":"proto_crc16","arguments":{"text":"{\"id\":1,\"op\":\"ping\",\"zero\":\"\\u0000\"}"}}}"#,
        ).unwrap();
        assert!(r.contains("\"id\":\"abc\""));
        assert!(r.contains("0xfbdf"));
        assert!(r.contains("\"isError\":false"));

        let enc = handle_request(
            r#"{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"proto_encode","arguments":{"text":"abc"}}}"#,
        ).unwrap();
        assert!(enc.contains("\"isError\":false") && enc.contains("chunks=1"));

        let bad = handle_request(
            r#"{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"nope","arguments":{}}}"#,
        ).unwrap();
        assert!(bad.contains("\"isError\":true") && bad.contains("unknown tool"));

        let jbad = handle_request(
            r#"{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"java_run","arguments":{"class":"../Evil"}}}"#,
        ).unwrap();
        assert!(jbad.contains("\"isError\":true") && jbad.contains("invalid Java class"));
    }

    #[test]
    fn cobs_framing_roundtrip_for_mcp() {
        let req = r#"{"jsonrpc":"2.0","id":7,"method":"ping"}"#;
        let mut wire = [0u8; 128];
        let mut dec = [0u8; 128];
        let wlen = encode_frame(req.as_bytes(), &mut wire).unwrap();
        let dlen = decode_frame(&wire[..wlen], &mut dec).unwrap();
        let resp = handle_request(core::str::from_utf8(&dec[..dlen]).unwrap()).unwrap();
        assert_eq!(resp, r#"{"jsonrpc":"2.0","id":7,"result":{}}"#);
    }
}
