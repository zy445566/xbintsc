/* -- sequential file read chunks ------------------------------------------ */

/*
 * Shared by `fs.createReadStream`, `FileHandle.createReadStream` and the
 * `stream/promises` pipeline. xbintsc's streams are synchronous, so a chunk is
 * read on demand from the descriptor; callers only have to remember the next
 * position. `end` is inclusive and `-1` means "until EOF". Returns
 * XT_UNDEFINED at EOF (and on read errors, which the caller reports).
 */

#if defined(_WIN32)
#define XT_FS_SEEK _lseeki64
#else
#define XT_FS_SEEK lseek
#endif

/* A chunk value: an encoding turns the bytes into a string, otherwise a
 * Uint8Array. TextDecoder reads its `length` plus numeric indices, so the
 * latter works for `decoder.decode(chunk)` just like a Node Buffer. */
static inline xt_value xt_fs_chunk_from_bytes(const unsigned char *data, size_t length,
                                              const char *encoding) {
  if (encoding != NULL) return xt_fs_encode_bytes(data, length, encoding);
  return xt_node_buffer_new(data, (uint32_t)length);
}

static inline xt_value xt_fs_read_chunk(int fd, long long *position, long long end,
                                        size_t chunk_size, const char *encoding, int *done) {
  *done = 1;
  if (fd < 0) return XT_UNDEFINED;
  size_t want = chunk_size > 0 ? chunk_size : 65536;
  if (end >= 0) {
    long long remaining = end - *position + 1;
    if (remaining <= 0) return XT_UNDEFINED;
    if ((long long)want > remaining) want = (size_t)remaining;
  }
  unsigned char *buffer = (unsigned char *)malloc(want);
  if (buffer == NULL) return XT_UNDEFINED;
  if (XT_FS_SEEK(fd, (long long)*position, SEEK_SET) < 0) {
    free(buffer);
    return XT_UNDEFINED;
  }
  ssize_t got = XT_FS_READ(fd, buffer, (unsigned int)want);
  if (got <= 0) {
    free(buffer);
    return XT_UNDEFINED;
  }
  xt_value chunk = xt_fs_chunk_from_bytes(buffer, (size_t)got, encoding);
  free(buffer);
  *position += (long long)got;
  *done = 0;
  return chunk;
}
