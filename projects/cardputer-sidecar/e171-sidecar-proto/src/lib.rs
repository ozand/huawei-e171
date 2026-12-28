//! Zero-dependency `#![no_std]` COBS + CRC16-CCITT framing codec.
//!
//! Shared wire format for Cardputer ADV (`ESP32` / `esp-rs`) <-> Huawei E171
//! (`armv5te-unknown-linux-gnueabi`, `Linux 6.1.119`, USB `CDC ACM`):
//! `COBS(payload || CRC16-CCITT_BE(payload)) || 0x00`
#![no_std]

/// Maximum host -> E171 write chunk (matches ChipIdea EP1 OUT buffer).
pub const MAX_CHUNK: usize = 64;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ProtoError {
    BufferTooSmall,
    UnexpectedZero,
    Truncated,
    FrameTooShort,
    CrcMismatch { rx: u16, calc: u16 },
}

/// Compute CRC16-CCITT (poly 0x1021, init 0xFFFF).
pub fn crc16_ccitt(data: &[u8]) -> u16 {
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

/// Worst-case COBS encoded length (excluding trailing delimiter).
pub const fn cobs_max_encoded_len(raw_len: usize) -> usize {
    raw_len + raw_len / 254 + 1
}

/// Encode `src` into `out` using COBS (no trailing 0x00 delimiter).
pub fn cobs_encode(src: &[u8], out: &mut [u8]) -> Result<usize, ProtoError> {
    if out.is_empty() {
        return Err(ProtoError::BufferTooSmall);
    }
    let mut code_idx = 0usize;
    let mut write_idx = 1usize;
    let mut code: u8 = 1;
    for &b in src {
        if b == 0 {
            out[code_idx] = code;
            if write_idx >= out.len() {
                return Err(ProtoError::BufferTooSmall);
            }
            code_idx = write_idx;
            write_idx += 1;
            code = 1;
        } else {
            if write_idx >= out.len() {
                return Err(ProtoError::BufferTooSmall);
            }
            out[write_idx] = b;
            write_idx += 1;
            code += 1;
            if code == 0xff {
                out[code_idx] = code;
                if write_idx >= out.len() {
                    return Err(ProtoError::BufferTooSmall);
                }
                code_idx = write_idx;
                write_idx += 1;
                code = 1;
            }
        }
    }
    out[code_idx] = code;
    Ok(write_idx)
}

/// Decode a COBS slice (without trailing 0x00 delimiter) into `out`.
pub fn cobs_decode(src: &[u8], out: &mut [u8]) -> Result<usize, ProtoError> {
    let mut i = 0usize;
    let mut w = 0usize;
    while i < src.len() {
        let code = src[i];
        if code == 0 {
            return Err(ProtoError::UnexpectedZero);
        }
        i += 1;
        let run = (code as usize) - 1;
        let end = i + run;
        if end > src.len() {
            return Err(ProtoError::Truncated);
        }
        if w + run > out.len() {
            return Err(ProtoError::BufferTooSmall);
        }
        out[w..w + run].copy_from_slice(&src[i..end]);
        w += run;
        i = end;
        if code != 0xff && i < src.len() {
            if w >= out.len() {
                return Err(ProtoError::BufferTooSmall);
            }
            out[w] = 0;
            w += 1;
        }
    }
    Ok(w)
}

/// Encode `payload` as `COBS(payload || CRC16-CCITT_BE(payload)) || 0x00`
/// into `out` with zero heap allocation and no scratch buffer.
pub fn encode_frame(payload: &[u8], out: &mut [u8]) -> Result<usize, ProtoError> {
    let crc = crc16_ccitt(payload).to_be_bytes();
    if out.is_empty() {
        return Err(ProtoError::BufferTooSmall);
    }
    let mut code_idx = 0usize;
    let mut write_idx = 1usize;
    let mut code: u8 = 1;
    for &b in payload.iter().chain(crc.iter()) {
        if b == 0 {
            out[code_idx] = code;
            if write_idx >= out.len() {
                return Err(ProtoError::BufferTooSmall);
            }
            code_idx = write_idx;
            write_idx += 1;
            code = 1;
        } else {
            if write_idx >= out.len() {
                return Err(ProtoError::BufferTooSmall);
            }
            out[write_idx] = b;
            write_idx += 1;
            code += 1;
            if code == 0xff {
                out[code_idx] = code;
                if write_idx >= out.len() {
                    return Err(ProtoError::BufferTooSmall);
                }
                code_idx = write_idx;
                write_idx += 1;
                code = 1;
            }
        }
    }
    out[code_idx] = code;
    if write_idx >= out.len() {
        return Err(ProtoError::BufferTooSmall);
    }
    out[write_idx] = 0x00;
    Ok(write_idx + 1)
}

/// Decode a COBS frame (optional trailing 0x00) and verify CRC16-CCITT.
/// On success writes the verified payload into `out` and returns its length.
pub fn decode_frame(wire: &[u8], out: &mut [u8]) -> Result<usize, ProtoError> {
    let body = match wire.last() {
        Some(0x00) => &wire[..wire.len() - 1],
        _ => wire,
    };
    let n = cobs_decode(body, out)?;
    if n < 3 {
        return Err(ProtoError::FrameTooShort);
    }
    let plen = n - 2;
    let rx = u16::from_be_bytes([out[plen], out[plen + 1]]);
    let calc = crc16_ccitt(&out[..plen]);
    if rx != calc {
        return Err(ProtoError::CrcMismatch { rx, calc });
    }
    Ok(plen)
}

/// Split an encoded wire frame into `<= MAX_CHUNK` (64 B) slices for EP1 OUT.
pub fn chunks64(wire: &[u8]) -> core::slice::Chunks<'_, u8> {
    wire.chunks(MAX_CHUNK)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frame_roundtrip_and_chunk64() {
        let payload = br#"{"id":1,"op":"ping","zero":"\u0000"}"#;
        let mut wire = [0u8; 128];
        let wlen = encode_frame(payload, &mut wire).unwrap();
        assert_eq!(wire[wlen - 1], 0x00);
        assert!(!wire[..wlen - 1].contains(&0x00));
        assert_eq!(crc16_ccitt(payload), 0xfbdf);

        for c in chunks64(&wire[..wlen]) {
            assert!(c.len() <= MAX_CHUNK);
        }
        let mut dec = [0u8; 128];
        let dlen = decode_frame(&wire[..wlen], &mut dec).unwrap();
        assert_eq!(&dec[..dlen], payload);
    }

    #[test]
    fn embedded_zeros_and_cobs_254_boundary() {
        let mut src = [0u8; 508];
        for (i, b) in src.iter_mut().enumerate() {
            *b = ((i % 254) + 1) as u8;
        }
        let mut wire = [0u8; 540];
        let wlen = encode_frame(&src, &mut wire).unwrap();
        assert!(!wire[..wlen - 1].contains(&0x00));
        let mut dec = [0u8; 540];
        let dlen = decode_frame(&wire[..wlen], &mut dec).unwrap();
        assert_eq!(&dec[..dlen], &src);

        let z = [1u8, 0, 2, 0, 0, 3, 4];
        let mut enc = [0u8; 16];
        let elen = cobs_encode(&z, &mut enc).unwrap();
        assert_eq!(elen, 8);
        let mut zd = [0u8; 16];
        let zlen = cobs_decode(&enc[..elen], &mut zd).unwrap();
        assert_eq!(&zd[..zlen], &z);
    }

    #[test]
    fn crc_mismatch_and_errors() {
        let mut wire = [0u8; 64];
        let wlen = encode_frame(b"hello", &mut wire).unwrap();
        wire[2] ^= 0x01;
        let mut dec = [0u8; 64];
        assert!(matches!(
            decode_frame(&wire[..wlen], &mut dec),
            Err(ProtoError::CrcMismatch { .. })
        ));
        assert_eq!(
            cobs_decode(&[1, 0, 2], &mut dec),
            Err(ProtoError::UnexpectedZero)
        );
        assert_eq!(
            encode_frame(b"hello", &mut wire[..4]),
            Err(ProtoError::BufferTooSmall)
        );
    }
}
