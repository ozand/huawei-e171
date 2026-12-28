//! Minimal static Rust binary for Huawei E171 (armv5te-unknown-linux-gnueabi).
//! Verifies COBS + CRC16-CCITT framing compatible with projects/cardputer-sidecar/
//! and measures a small integer loop with std::time::Instant.
use std::time::Instant;

fn crc16_ccitt(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xffff;
    for &b in data {
        crc ^= (b as u16) << 8;
        for _ in 0..8 {
            crc = if (crc & 0x8000) != 0 {
                (crc << 1) ^ 0x1021
            } else {
                crc << 1
            };
        }
    }
    crc
}

fn cobs_encode(src: &[u8], out: &mut Vec<u8>) {
    out.clear();
    let mut code_idx = 0;
    out.push(0);
    let mut code: u8 = 1;
    for &b in src {
        if b == 0 {
            out[code_idx] = code;
            code_idx = out.len();
            out.push(0);
            code = 1;
        } else {
            out.push(b);
            code += 1;
            if code == 0xff {
                out[code_idx] = code;
                code_idx = out.len();
                out.push(0);
                code = 1;
            }
        }
    }
    out[code_idx] = code;
}

fn cobs_decode(src: &[u8], out: &mut Vec<u8>) -> Result<(), &'static str> {
    out.clear();
    let mut i = 0;
    while i < src.len() {
        let code = src[i];
        if code == 0 {
            return Err("unexpected zero");
        }
        i += 1;
        let end = i + (code as usize) - 1;
        if end > src.len() {
            return Err("truncated");
        }
        out.extend_from_slice(&src[i..end]);
        i = end;
        if code != 0xff && i < src.len() {
            out.push(0);
        }
    }
    Ok(())
}

fn main() {
    let payload = br#"{"id":1,"op":"ping","zero":"\u0000"}"#;
    let mut frame = payload.to_vec();
    let crc = crc16_ccitt(payload);
    frame.extend_from_slice(&crc.to_be_bytes());

    let mut enc = Vec::new();
    let mut dec = Vec::new();
    let t0 = Instant::now();
    for _ in 0..1000 {
        cobs_encode(&frame, &mut enc);
        cobs_decode(&enc, &mut dec).expect("cobs decode failed");
    }
    let us = t0.elapsed().as_micros();
    let ok = dec == frame && !enc.contains(&0);

    // Also test embedded-zero byte stream
    let ztest = [1u8, 0, 2, 0, 0, 3, 4];
    cobs_encode(&ztest, &mut enc);
    cobs_decode(&enc, &mut dec).expect("ztest decode failed");
    let zok = dec == ztest;

    println!(
        "RUST_ARMV5TE_OK arch={} crc16=0x{:04x} cobs_ok={} zero_ok={} iters=1000 total_us={} enc_len={}",
        std::env::consts::ARCH,
        crc,
        ok as u8,
        zok as u8,
        us,
        enc.len()
    );
    if !ok || !zok {
        std::process::exit(1);
    }
}
