/* SPDX-License-Identifier: GPL-2.0-only */
/* Minimal freestanding SHA-256 (FIPS 180-4) for Huawei E171 Stage 3/4. */
#ifndef E171_SHA256_H
#define E171_SHA256_H

struct e171_sha256 {
	unsigned int h[8];
	unsigned long long len;
	unsigned int n;
	unsigned char buf[64];
};

static inline unsigned int sha_rotr(unsigned int x, int k)
{
	return (x >> k) | (x << (32 - k));
}

static void sha256_block(struct e171_sha256 *s, const unsigned char *p)
{
	static const unsigned int K[64] = {
		0x428a2f98U,0x71374491U,0xb5c0fbcfU,0xe9b5dba5U,0x3956c25bU,0x59f111f1U,0x923f82a4U,0xab1c5ed5U,
		0xd807aa98U,0x12835b01U,0x243185beU,0x550c7dc3U,0x72be5d74U,0x80deb1feU,0x9bdc06a7U,0xc19bf174U,
		0xe49b69c1U,0xefbe4786U,0x0fc19dc6U,0x240ca1ccU,0x2de92c6fU,0x4a7484aaU,0x5cb0a9dcU,0x76f988daU,
		0x983e5152U,0xa831c66dU,0xb00327c8U,0xbf597fc7U,0xc6e00bf3U,0xd5a79147U,0x06ca6351U,0x14292967U,
		0x27b70a85U,0x2e1b2138U,0x4d2c6dfcU,0x53380d13U,0x650a7354U,0x766a0abbU,0x81c2c92eU,0x92722c85U,
		0xa2bfe8a1U,0xa81a664bU,0xc24b8b70U,0xc76c51a3U,0xd192e819U,0xd6990624U,0xf40e3585U,0x106aa070U,
		0x19a4c116U,0x1e376c08U,0x2748774cU,0x34b0bcb5U,0x391c0cb3U,0x4ed8aa4aU,0x5b9cca4fU,0x682e6ff3U,
		0x748f82eeU,0x78a5636fU,0x84c87814U,0x8cc70208U,0x90befffaU,0xa4506cebU,0xbef9a3f7U,0xc67178f2U
	};
	unsigned int w[64], a, b, c, d, e, f, g, hh, i;
	for (i = 0; i < 16; i++)
		w[i] = ((unsigned int)p[i*4] << 24) | ((unsigned int)p[i*4+1] << 16) |
		       ((unsigned int)p[i*4+2] << 8) | p[i*4+3];
	for (i = 16; i < 64; i++) {
		unsigned int s0 = sha_rotr(w[i-15], 7) ^ sha_rotr(w[i-15], 18) ^ (w[i-15] >> 3);
		unsigned int s1 = sha_rotr(w[i-2], 17) ^ sha_rotr(w[i-2], 19) ^ (w[i-2] >> 10);
		w[i] = w[i-16] + s0 + w[i-7] + s1;
	}
	a=s->h[0]; b=s->h[1]; c=s->h[2]; d=s->h[3]; e=s->h[4]; f=s->h[5]; g=s->h[6]; hh=s->h[7];
	for (i = 0; i < 64; i++) {
		unsigned int S1 = sha_rotr(e, 6) ^ sha_rotr(e, 11) ^ sha_rotr(e, 25);
		unsigned int ch = (e & f) ^ (~e & g);
		unsigned int t1 = hh + S1 + ch + K[i] + w[i];
		unsigned int S0 = sha_rotr(a, 2) ^ sha_rotr(a, 13) ^ sha_rotr(a, 22);
		unsigned int maj = (a & b) ^ (a & c) ^ (b & c);
		unsigned int t2 = S0 + maj;
		hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
	}
	s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d;
	s->h[4]+=e; s->h[5]+=f; s->h[6]+=g; s->h[7]+=hh;
}

static void sha256_init(struct e171_sha256 *s)
{
	s->h[0]=0x6a09e667U; s->h[1]=0xbb67ae85U; s->h[2]=0x3c6ef372U; s->h[3]=0xa54ff53aU;
	s->h[4]=0x510e527fU; s->h[5]=0x9b05688cU; s->h[6]=0x1f83d9abU; s->h[7]=0x5be0cd19U;
	s->len = 0;
	s->n = 0;
}

static void sha256_update(struct e171_sha256 *s, const unsigned char *d, unsigned long len)
{
	while (len--) {
		s->buf[s->n++] = *d++;
		s->len++;
		if (s->n == 64) { sha256_block(s, s->buf); s->n = 0; }
	}
}

static void sha256_final_hex(struct e171_sha256 *s, char out[65])
{
	static const char hx[] = "0123456789abcdef";
	unsigned long long bits = s->len * 8ULL;
	unsigned int i;
	s->buf[s->n++] = 0x80;
	if (s->n > 56) {
		while (s->n < 64) s->buf[s->n++] = 0;
		sha256_block(s, s->buf);
		s->n = 0;
	}
	while (s->n < 56) s->buf[s->n++] = 0;
	for (i = 0; i < 8; i++) s->buf[56 + i] = (unsigned char)(bits >> (56 - i * 8));
	sha256_block(s, s->buf);
	for (i = 0; i < 8; i++) {
		int k;
		for (k = 7; k >= 0; k--)
			out[i * 8 + (7 - k)] = hx[(s->h[i] >> (k * 4)) & 0xf];
	}
	out[64] = '\0';
}

#endif
