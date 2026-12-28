//! Minimal zero-dependency JSON helpers for MCP JSON-RPC 2.0 payloads.

pub fn json_escape(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 2);
    for ch in s.chars() {
        match ch {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out
}

pub fn json_str(s: &str) -> String {
    format!("\"{}\"", json_escape(s))
}

fn skip_ws(b: &[u8], mut i: usize) -> usize {
    while i < b.len() && matches!(b[i], b' ' | b'\t' | b'\r' | b'\n') {
        i += 1;
    }
    i
}

fn parse_string_at(b: &[u8], mut i: usize) -> Option<(String, usize)> {
    if b.get(i) != Some(&b'"') {
        return None;
    }
    i += 1;
    let mut buf = Vec::new();
    while i < b.len() {
        let c = b[i];
        i += 1;
        if c == b'"' {
            return String::from_utf8(buf).ok().map(|s| (s, i));
        }
        if c == b'\\' {
            let e = *b.get(i)?;
            i += 1;
            match e {
                b'"' => buf.push(b'"'),
                b'\\' => buf.push(b'\\'),
                b'/' => buf.push(b'/'),
                b'n' => buf.push(b'\n'),
                b'r' => buf.push(b'\r'),
                b't' => buf.push(b'\t'),
                b'b' => buf.push(b'\x08'),
                b'f' => buf.push(b'\x0c'),
                b'u' if i + 4 <= b.len() => {
                    let h = core::str::from_utf8(&b[i..i + 4]).ok()?;
                    let ch = char::from_u32(u32::from_str_radix(h, 16).ok()?)?;
                    let mut tmp = [0u8; 4];
                    buf.extend_from_slice(ch.encode_utf8(&mut tmp).as_bytes());
                    i += 4;
                }
                _ => return None,
            }
        } else {
            buf.push(c);
        }
    }
    None
}

fn skip_value(b: &[u8], i: usize) -> Option<usize> {
    let i = skip_ws(b, i);
    match *b.get(i)? {
        b'"' => parse_string_at(b, i).map(|(_, end)| end),
        b'{' | b'[' => {
            let mut depth = 0usize;
            let mut j = i;
            while j < b.len() {
                match b[j] {
                    b'"' => j = parse_string_at(b, j)?.1,
                    b'{' | b'[' => {
                        depth += 1;
                        j += 1;
                    }
                    b'}' | b']' => {
                        depth -= 1;
                        j += 1;
                        if depth == 0 {
                            return Some(j);
                        }
                    }
                    _ => j += 1,
                }
            }
            None
        }
        _ => {
            let mut j = i;
            while j < b.len() && !matches!(b[j], b',' | b'}' | b']' | b' ' | b'\t' | b'\r' | b'\n') {
                j += 1;
            }
            Some(j)
        }
    }
}

/// Extract the raw JSON slice for top-level `key` inside a JSON object string.
pub fn extract_raw_field<'a>(obj: &'a str, key: &str) -> Option<&'a str> {
    let b = obj.as_bytes();
    let mut i = skip_ws(b, 0);
    if b.get(i) != Some(&b'{') {
        return None;
    }
    i = skip_ws(b, i + 1);
    while i < b.len() && b[i] != b'}' {
        let (k, after_k) = parse_string_at(b, i)?;
        let colon = skip_ws(b, after_k);
        if b.get(colon) != Some(&b':') {
            return None;
        }
        let v_start = skip_ws(b, colon + 1);
        let v_end = skip_value(b, v_start)?;
        if k == key {
            return core::str::from_utf8(&b[v_start..v_end]).ok();
        }
        i = skip_ws(b, v_end);
        if b.get(i) == Some(&b',') {
            i = skip_ws(b, i + 1);
        }
    }
    None
}

pub fn extract_string_field(obj: &str, key: &str) -> Option<String> {
    let raw = extract_raw_field(obj, key)?;
    parse_string_at(raw.as_bytes(), 0).map(|(s, _)| s)
}

pub fn extract_object_field<'a>(obj: &'a str, key: &str) -> Option<&'a str> {
    let raw = extract_raw_field(obj, key)?;
    raw.starts_with('{').then_some(raw)
}
