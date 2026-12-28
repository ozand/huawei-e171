//! Minimal static Rust binary for Huawei E171 (armv5te-unknown-linux-gnueabi).
//! Uses the shared zero-dependency `#![no_std]` crate `e171-sidecar-proto`.
use e171_sidecar_proto::{chunks64, cobs_decode, cobs_encode, crc16_ccitt, decode_frame, encode_frame};
use std::time::Instant;

fn main() {
    let payload = br#"{"id":1,"op":"ping","zero":"\u0000"}"#;
    let crc = crc16_ccitt(payload);

    let mut wire = [0u8; 128];
    let mut dec = [0u8; 128];
    let mut wlen = 0usize;
    let mut dlen = 0usize;

    let t0 = Instant::now();
    for _ in 0..1000 {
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
        "RUST_ARMV5TE_OK arch={} crc16=0x{:04x} cobs_ok={} zero_ok={} iters=1000 total_us={} enc_len={} chunks={}",
        std::env::consts::ARCH,
        crc,
        ok as u8,
        zok as u8,
        us,
        elen,
        n_chunks
    );
    if !ok || !zok {
        std::process::exit(1);
    }
}
