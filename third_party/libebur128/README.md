# libebur128

Sources from [libebur128 v1.2.6](https://github.com/jiixyj/libebur128/tree/v1.2.6)
at commit `67b33abe1558160ed76ada1322329b0e9e058b02`.

ClipForge uses the integrated loudness meter. The upstream MIT license is in
`COPYING`; the BSD-licensed portability header retains its notice in `sys/queue.h`.

Local patch: `ebur128_set_max_window` zero-initializes the replacement audio
buffer at allocation, before freeing the old buffer and publishing the new one.
