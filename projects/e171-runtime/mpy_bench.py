import binascii, collections, gc, hashlib, heapq, json, math, random, re, struct, sys, time

def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else ((crc << 1) & 0xFFFF)
    return crc

payload = b'{"id":1,"op":"ping","zero":"\\u0000"}'
crc = crc16(payload)
t0 = time.ticks_us() if hasattr(time, "ticks_us") else int(time.time() * 1000000)
for _ in range(100):
    crc = crc16(payload)
t1 = time.ticks_us() if hasattr(time, "ticks_us") else int(time.time() * 1000000)
us_100 = time.ticks_diff(t1, t0) if hasattr(time, "ticks_diff") else (t1 - t0)

h = binascii.hexlify(hashlib.sha256(b"abc").digest()).decode()
m = re.match(r"e171-(\d+)", "e171-6119")
dq = collections.deque((), 4)
dq.append(1); dq.append(2)
pq = [5, 1, 3]; heapq.heapify(pq)
packed = struct.pack(">HH", crc, 64)
gc.collect()
print("MPY_EXT_OK crc16=0x%04x est_1000_us=%d sha256_abc_8=%s re=%s struct=%s heap0=%d sqrt2=%.3f rand=%d gc_free=%d" % (
    crc, us_100 * 10, h[:8], m.group(1) if m else "no",
    binascii.hexlify(packed).decode(), pq[0], math.sqrt(2), random.getrandbits(8), gc.mem_free()
))
print("MPY_MODS=" + ",".join(sorted(sys.modules.keys())))
print("MPY_BIGINT=" + str(10**30 + 7) + " JSON=" + json.dumps({"ok": True}))
