//! Minimal static Rust binary for Huawei E171 (armv5te-unknown-linux-gnueabi).
//! Uses the shared zero-dependency `#![no_std]` crate `e171-sidecar-proto`.
use e171_sidecar_proto::{
    chunks64, cobs_decode, cobs_encode, crc16_ccitt, decode_frame, encode_frame, MAX_CHUNK,
};
use std::time::Instant;

fn run_probe(iters: usize) {
    let payload = br#"{"id":1,"op":"ping","zero":"\u0000"}"#;
    let crc = crc16_ccitt(payload);

    let mut wire = [0u8; 128];
    let mut dec = [0u8; 128];
    let mut wlen = 0usize;
    let mut dlen = 0usize;

    let t0 = Instant::now();
    for _ in 0..iters {
        wlen = encode_frame(payload, &mut wire).expect("encode_frame failed");
        dlen = decode_frame(&wire[..wlen], &mut dec).expect("decode_frame failed");
    }
    let us = t0.elapsed().as_micros();
    let ok = &dec[..dlen] == payload && !wire[..wlen - 1].contains(&0);
    let n_chunks = chunks64(&wire[..wlen]).count();

    let ztest = [1u8, 0, 2, 0, 0, 3, 4];
    let mut enc = [0u8; 16];
    let mut zdec = [0u8; 16];
    let elen = cobs_encode(&ztest, &mut enc).expect("ztest encode failed");
    let zlen = cobs_decode(&enc[..elen], &mut zdec).expect("ztest decode failed");
    let zok = &zdec[..zlen] == ztest;

    println!(
        "RUST_ARMV5TE_OK arch={} crc16=0x{:04x} cobs_ok={} zero_ok={} iters={} total_us={} enc_len={} chunks={}",
        std::env::consts::ARCH, crc, ok as u8, zok as u8, iters, us, elen, n_chunks
    );
    if !ok || !zok {
        std::process::exit(1);
    }
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match args.first().map(|s| s.as_str()) {
        None | Some("probe") => run_probe(1000),
        Some("bench") => {
            let n = args.get(1).and_then(|s| s.parse().ok()).unwrap_or(1000);
            run_probe(n);
        }
        Some("crc16") => {
            let text = args[1..].join(" ");
            println!("0x{:04x}", crc16_ccitt(text.as_bytes()));
        }
        Some("encode") => {
            let text = args[1..].join(" ");
            let mut wire = vec![0u8; text.len() + text.len() / 254 + 8];
            let wlen = encode_frame(text.as_bytes(), &mut wire).expect("encode_frame");
            let hex: String = wire[..wlen].iter().map(|b| format!("{:02x}", b)).collect();
            println!("len={} chunks={} hex={}", wlen, chunks64(&wire[..wlen]).count(), hex);
        }
        Some("info") => {
            println!(
                "rust-armv5te arch={} ptr_bits={} max_chunk={} proto=e171-sidecar-proto/0.1.0",
                std::env::consts::ARCH,
                std::mem::size_of::<usize>() * 8,
                MAX_CHUNK
            );
        }
        Some(other) => {
            eprintln!("usage: e171-rust-probe [probe|bench N|crc16 TEXT|encode TEXT|info] (got: {})", other);
            std::process::exit(2);
        }
    }
}
