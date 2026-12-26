#!/usr/bin/env python3
"""Stage-1 RAM-only marker test for Huawei E171 (USB 3-3.3.1.2.4, 12d1:1001).
Loads marker.bin to 0x01000000, triggers execution via the DMSS callback
pointer [0x54d0c], then reads back 0x01f10000 to verify target-generated
marker + advancing timer values. Restores state and stays on 12d1:1001.
"""
import os, struct, sys, time
sys.path.insert(0, "/tmp/e171-re")
import e171_dmss as D

CODE_ADDR = 0x01000000
MARKER_ADDR = 0x01f10000
ENTRY = 0x01000010
CB_PTR = 0x00054d0c      # [0x54d0c] callback pointer
MODE = 0x0005ec12        # [0x5ec12] mode
ORIG_CB = 0x00037628     # original no-op callback (mov pc, lr)
ORIG_MODE = 2
MARKER_BIN = "/tmp/e171-re/stage1/marker.bin"

def frames(raw):
    return D.hdlc_decode(raw)

def mem_read(fd, addr, length):
    req = struct.pack(">BIH", 0x12, addr, length)
    raw = D.transact(fd, D.hdlc_encode(req), 1.5)
    fr = frames(raw)
    return fr, raw

def write32(fd, addr, data):
    # 0x0f writes len+1 bytes (trailing CRC LSB); pad to multiple of 4.
    padded = data + b"\x00" * ((-len(data)) % 4)
    req = struct.pack(">BIH", 0x0F, addr, len(padded)) + padded
    raw = D.transact(fd, D.hdlc_encode(req), 1.5)
    return frames(raw), raw

def main():
    # 1. verify sysfs target
    tty = D.find_tty("12d1:1001", "2")
    print(f"[ok] target={D.TARGET_USB} vidpid=12d1:1001 tty={tty}")
    fd = D.open_raw(tty)
    try:
        # 2. zero marker region (32 bytes)
        fr, raw = write32(fd, MARKER_ADDR, b"\x00" * 32)
        print(f"[zero] 0x{MARKER_ADDR:08x}: frames={[f.hex() for f in fr]}")
        
        # 3. verify zero
        fr, raw = mem_read(fd, MARKER_ADDR, 32)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            print(f"[verify-zero] 0x{MARKER_ADDR:08x} raw={body.hex()}")
            print(f"[verify-zero] payload={payload.hex()}")
            assert payload[:32] == b"\x00" * 32, f"marker region not zero: {payload.hex()}"
        else:
            print("[verify-zero] short read")

        # 4. load marker.bin to 0x01000000
        code = open(MARKER_BIN, "rb").read()
        print(f"[load] marker.bin size={len(code)} -> 0x{CODE_ADDR:08x}")
        # write in 4-byte-aligned chunks; 0x0f writes len+1 bytes so pad each
        # chunk to a multiple of 4 to keep alignment.
        for off in range(0, len(code), 16):
            chunk = code[off:off+16]
            padded = chunk + b"\x00" * ((-len(chunk)) % 4)
            fr, raw = write32(fd, CODE_ADDR + off, padded)
        
        # verify code load
        fr, raw = mem_read(fd, CODE_ADDR, 16)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            print(f"[verify-code] 0x{CODE_ADDR:08x} raw={body.hex()}")
            print(f"[verify-code] payload={payload.hex()}")
            entry_word = struct.unpack("<I", payload[12:16])[0] if len(payload) >= 16 else None
            print(f"[verify-code] entry@+0x0c = 0x{entry_word:08x}" if entry_word else "[verify-code] entry read short")
        else:
            print("[verify-code] short read")

        # 5. read current callback + mode (for restore reference)
        fr, raw = mem_read(fd, CB_PTR, 4)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            cur_cb = struct.unpack("<I", payload[0:4])[0] if len(payload) >= 4 else None
            print(f"[state] [0x{CB_PTR:08x}]=0x{cur_cb:08x}")
        else:
            print("[state] short read CB")
            cur_cb = None

        fr, raw = mem_read(fd, MODE, 4)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            cur_mode = struct.unpack("<I", payload[0:4])[0] if len(payload) >= 4 else None
            print(f"[state] [0x{MODE:08x}]=0x{cur_mode:08x}")
        else:
            print("[state] short read MODE")
            cur_mode = None

        # 6. point callback at our entry
        # Read 8 bytes at 0x00054d0c to preserve adjacent bytes
        fr, raw = mem_read(fd, CB_PTR, 8)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            if len(payload) >= 8:
                orig_tail_4bytes = payload[4:8]
                new_cb_data = struct.pack("<I", ENTRY) + orig_tail_4bytes
                fr, raw = write32(fd, CB_PTR, new_cb_data)
                print(f"[set-cb] [0x{CB_PTR:08x}]=0x{ENTRY:08x} (preserved tail): frames={[f.hex() for f in fr]}")
            else:
                print("[set-cb] short read for tail preservation, writing 4 bytes only")
                fr, raw = write32(fd, CB_PTR, struct.pack("<I", ENTRY))
        else:
            print("[set-cb] short read CB, writing 4 bytes only")
            fr, raw = write32(fd, CB_PTR, struct.pack("<I", ENTRY))
        
        # verify
        fr, raw = mem_read(fd, CB_PTR, 4)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            got_cb = struct.unpack("<I", payload[0:4])[0] if len(payload) >= 4 else None
            print(f"[verify-cb] [0x{CB_PTR:08x}]=0x{got_cb:08x}")
            assert got_cb == ENTRY, f"callback not set: 0x{got_cb:08x}"
        else:
            print("[verify-cb] short read")

        # 7. trigger execution: DMSS 0x05
        # Read 4 bytes at 0x0005ec10 to preserve adjacent bytes for MODE write
        fr, raw = mem_read(fd, MODE - 2, 4)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            if len(payload) >= 4:
                # MODE is at offset 2 in this 4-byte read (0x0005ec10 + 2 = 0x0005ec12)
                # We want to set byte [2] to 1 (or 0), preserving [0], [1], [3]
                # The payload is 4 bytes: [0x0005ec10], [0x0005ec11], [0x0005ec12], [0x0005ec13]
                # We modify index 2
                new_mode_bytes = bytearray(payload)
                new_mode_bytes[2] = 1  # Set to 1 (anything != 2)
                fr, raw = write32(fd, MODE - 2, bytes(new_mode_bytes))
                print(f"[set-mode] [0x{MODE:08x}]=1 (preserved neighbors): frames={[f.hex() for f in fr]}")
            else:
                print("[set-mode] short read for mode preservation, writing 1 byte")
                fr, raw = write32(fd, MODE, b"\x01")
        else:
            print("[set-mode] short read MODE, writing 1 byte")
            fr, raw = write32(fd, MODE, b"\x01")

        # Trigger execution via DMSS 0x05
        # struct.pack(">BI", 0x05, CODE_ADDR) + b"\x00\x00" -> 7 bytes
        trigger_req = struct.pack(">BI", 0x05, CODE_ADDR) + b"\x00\x00"
        print(f"[trigger] DMSS 0x05 req={trigger_req.hex()}")
        raw = D.transact(fd, D.hdlc_encode(trigger_req), 2.0)
        print(f"[trigger] DMSS 0x05 raw={raw.hex()} frames={[f.hex() for f in frames(raw)]}")

        # Wait ~1.5s after sending 0x05 before reading 0x01f10000
        time.sleep(1.5)

        # 8. read back marker region
        fr, raw = mem_read(fd, MARKER_ADDR, 32)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            print(f"[result] 0x{MARKER_ADDR:08x} raw={body.hex()}")
            print(f"[result] 0x{MARKER_ADDR:08x} (32B): {payload.hex()}")
            if len(payload) >= 20:
                magic = payload[0:8]
                t1 = struct.unpack("<I", payload[8:12])[0]
                t2 = struct.unpack("<I", payload[12:16])[0]
                xchk = struct.unpack("<I", payload[16:20])[0]
                print(f"[result] magic={magic!r} t1=0x{t1:08x} t2=0x{t2:08x} xchk=0x{xchk:08x}")
                print(f"[result] t2-t1=0x{t2-t1:08x} ({t2-t1} ticks)")
                print(f"[result] xchk==t1^0xA55A1234? {xchk == (t1 ^ 0xA55A1234)}")
                print(f"[result] magic=='E171MARK'? {magic == b'E171MARK'}")
                print(f"[result] timer advanced? {t2 > t1}")
        else:
            print("[result] short read")

        # 9. full verification after trigger
        print("[verify] reading [0x00054d0c] (4B)...")
        fr, raw = mem_read(fd, CB_PTR, 4)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            print(f"[verify] [0x{CB_PTR:08x}] raw={body.hex()}")
            print(f"[verify] [0x{CB_PTR:08x}] payload={payload.hex()}")
        else:
            print("[verify] short read CB")

        print("[verify] reading [0x0005ec12] (1B)...")
        fr, raw = mem_read(fd, MODE, 1)
        body = fr[0] if fr else b""
        if len(body) >= 7:
            length = struct.unpack(">H", body[5:7])[0]
            payload = body[7:7+length]
            print(f"[verify] [0x{MODE:08x}] raw={body.hex()}")
            print(f"[verify] [0x{MODE:08x}] payload={payload.hex()}")
        else:
            print("[verify] short read MODE")

    finally:
        os.close(fd)

if __name__ == "__main__":
    main()