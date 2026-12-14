/*
 * The `__kind` tag every node-stream object carries.
 *
 * Shared by `stream.c` (which creates the streams) and `pipeline.c` (which
 * classifies sources, transforms and destinations), so the numbers stay in one
 * place.
 */

#ifndef XT_STREAM_KINDS_H
#define XT_STREAM_KINDS_H

typedef enum {
  XT_STREAM_READABLE = 0,
  XT_STREAM_WRITABLE = 1,
  XT_STREAM_DUPLEX = 2,
  XT_STREAM_TRANSFORM = 3,
  XT_STREAM_PASSTHROUGH = 4,
} xt_stream_kind;

#endif /* XT_STREAM_KINDS_H */
