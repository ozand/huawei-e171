#ifndef E171_MOE_FORMAT_H
#define E171_MOE_FORMAT_H

#include <stdint.h>

#define EMOE_MAGIC   0x454D4F45u /* "EMOE" */
#define EMOE_VERSION 1u

#define EMOE_MODE_INT8      0u
#define EMOE_MODE_BITNET    1u /* 2-bit ternary: 4 trits/byte (00->0, 01->+1, 11->-1) */
#define EMOE_MODE_BITNET_T5 2u /* base-3 ternary: 5 trits/byte (1.6 b/w, d=w+1) */

/* Fixed 64-byte header (16 x uint32_t, little-endian) */
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t weight_mode;   /* EMOE_MODE_INT8 or EMOE_MODE_BITNET */
    uint32_t ext_emb;       /* 1 if tok_embeddings live in separate .emb file */
    uint32_t dim;
    uint32_t hidden_dim;    /* per-expert FFN hidden dim */
    uint32_t n_layers;      /* unique blocks stored in file */
    uint32_t loop_count;    /* times each block is executed (weight sharing) */
    uint32_t n_heads;
    uint32_t n_kv_heads;
    uint32_t n_experts;
    uint32_t top_k;         /* v1 engine uses top_k = 1 */
    uint32_t vocab_size;
    uint32_t max_seq_len;
    uint32_t tied_head;     /* 1 if lm_head shares embedded tok_embeddings */
    uint32_t reserved;
} MoeHeader;

/*
 * File layout after MoeHeader:
 *   1. If !ext_emb: int32 emb_scale_q16 + int8 tok_emb[vocab_size * dim] (pad4)
 *   2. If !tied_head: linear per-row lm_head [vocab_size x dim] (always INT8)
 *      Linear format:
 *        uint32 in_dim, out_dim, mode, stride_bytes
 *        int32  row_scale_q16[out_dim]
 *        uint8  data[out_dim * stride_bytes] (4-byte aligned)
 *   3. For each layer l in 0..n_layers-1:
 *        Norm attn_norm  (int32 scale_q16 + int8 w[dim] pad4)
 *        Linear wq       [dim x dim]
 *        Linear wk       [kv_dim x dim]
 *        Linear wv       [kv_dim x dim]
 *        Linear wo       [dim x dim]
 *        Norm ffn_norm   (int32 scale_q16 + int8 w[dim] pad4)
 *        Linear router   [n_experts x dim] (always INT8)
 *        For each expert e in 0..n_experts-1:
 *          Linear w1     [hidden_dim x dim]
 *          Linear w2     [dim x hidden_dim]
 *          Linear w3     [hidden_dim x dim]
 *   4. Norm final_norm   (int32 scale_q16 + int8 w[dim] pad4)
 *
 * External .emb file (when ext_emb == 1):
 *   uint32 magic ("EEMB" = 0x45454D42), vocab_size, dim, scale_q16
 *   int8   rows[vocab_size * row_stride] (row_stride = (dim + 3) & ~3)
 */
#define EEMB_MAGIC 0x45454D42u

#endif
