/* -- positional descriptor I/O -------------------------------------------- */

/*
 * Positional reads/writes must not move the descriptor's file position: Node
 * (via libuv) uses `pread`/`pwrite`, so `FileHandle.readFile()` and plain
 * `FileHandle.read()` continue from the position the caller left, and a
 * positional read does not disturb it.
 *
 * The Windows CRT has no `pread`/`pwrite`, so save the current offset, seek,
 * transfer and restore it. Two operations on one descriptor still serialize in
 * the runtime's async pool in practice; a caller sharing a descriptor across
 * concurrent operations observes the same hazard as `lseek`+`read` pairs.
 */
static inline ssize_t xt_fs_pread(int fd, void *buffer, size_t length, long long position) {
#if defined(_WIN32)
  int64_t saved = _lseeki64(fd, 0, SEEK_CUR);
  if (saved < 0) return -1;
  if (_lseeki64(fd, position, SEEK_SET) < 0) return -1;
  int count = _read(fd, buffer, (unsigned int)length);
  int savedError = errno;
  if (_lseeki64(fd, saved, SEEK_SET) < 0 && count >= 0) {
    savedError = errno;
    count = -1;
  }
  errno = savedError;
  return (ssize_t)count;
#else
  return pread(fd, buffer, length, (off_t)position);
#endif
}

static inline ssize_t xt_fs_pwrite(int fd, const void *buffer, size_t length, long long position) {
#if defined(_WIN32)
  int64_t saved = _lseeki64(fd, 0, SEEK_CUR);
  if (saved < 0) return -1;
  if (_lseeki64(fd, position, SEEK_SET) < 0) return -1;
  int count = _write(fd, buffer, (unsigned int)length);
  int savedError = errno;
  if (_lseeki64(fd, saved, SEEK_SET) < 0 && count >= 0) {
    savedError = errno;
    count = -1;
  }
  errno = savedError;
  return (ssize_t)count;
#else
  return pwrite(fd, buffer, length, (off_t)position);
#endif
}
