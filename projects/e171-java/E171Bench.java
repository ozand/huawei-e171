public class E171Bench {
    static int crc16(byte[] data) {
        int crc = 0xFFFF;
        for (int i = 0; i < data.length; i++) {
            crc ^= (data[i] & 0xFF) << 8;
            for (int j = 0; j < 8; j++) {
                if ((crc & 0x8000) != 0) {
                    crc = ((crc << 1) ^ 0x1021) & 0xFFFF;
                } else {
                    crc = (crc << 1) & 0xFFFF;
                }
            }
        }
        return crc;
    }

    public static void main(String[] args) {
        String s = "{\"id\":1,\"op\":\"ping\",\"zero\":\"\\u0000\"}";
        byte[] b = s.getBytes();
        int crc = crc16(b);
        int iters = 1000;
        long t0 = System.currentTimeMillis();
        int acc = 0;
        for (int k = 0; k < iters; k++) {
            acc ^= crc16(b);
        }
        long ms = System.currentTimeMillis() - t0;
        System.out.println("JAVA_MINIJVM_OK crc16=0x" + Integer.toHexString(crc)
                + " iters=" + iters + " total_ms=" + ms + " acc=" + acc);
        System.out.println("JAVA_FREE_MEM=" + Runtime.getRuntime().freeMemory()
                + " TOTAL_MEM=" + Runtime.getRuntime().totalMemory());
    }
}
