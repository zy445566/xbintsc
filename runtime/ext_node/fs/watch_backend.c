/*
 * Polling file-watching backend (see watch_backend.h).
 *
 * One thread per watcher keeps the last snapshot of the watched path and polls
 * it every `interval_ms`. A global pipe/socket wakes the reactor when events
 * are queued; the reactor's main thread drains every watcher and calls the
 * per-watcher delivery callback.
 */

#if defined(_WIN32)
#include <winsock2.h>
#include <process.h>
#endif

#include "async_job.h"
#include "watch_backend.h"

#include <errno.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#define XT_FS_WATCH_DEFAULT_INTERVAL_MS 100
#define XT_FS_WATCH_MAX_DEPTH 32

/* -- snapshot -------------------------------------------------------------- */

typedef struct {
  char *name;
  unsigned int mode;
  long long mtime_ticks;
  long long size;
} xt_fs_watch_entry;

typedef struct {
  xt_fs_watch_entry *items;
  size_t count;
  size_t capacity;
} xt_fs_watch_snapshot;

typedef struct xt_fs_watch_event {
  struct xt_fs_watch_event *next;
  char *name;
  int change;
} xt_fs_watch_event;

struct xt_fs_watch_backend {
  struct xt_fs_watch_backend *next;
  char *path;
  char *base;
  int is_dir;
  int recursive;
  int interval_ms;
  int stop;
  int active;
  xt_fs_watch_deliver deliver;
  void *userdata;
  xt_fs_watch_event *head;
  xt_fs_watch_event *tail;
  xt_fs_watch_snapshot snapshot;
#if defined(_WIN32)
  HANDLE thread;
#else
  pthread_t thread;
#endif
};

/* -- global pump ----------------------------------------------------------- */

static xt_fs_watch_backend *g_watch_list = NULL;
static int g_watch_registered = 0;
static int g_watch_active = 0;

#if defined(_WIN32)
static SRWLOCK g_watch_lock = SRWLOCK_INIT;
static CONDITION_VARIABLE g_watch_cond = CONDITION_VARIABLE_INIT;
static SOCKET g_watch_wake_socket = INVALID_SOCKET;
#define XT_WATCH_LOCK() AcquireSRWLockExclusive(&g_watch_lock)
#define XT_WATCH_UNLOCK() ReleaseSRWLockExclusive(&g_watch_lock)
#define XT_WATCH_BROADCAST() WakeAllConditionVariable(&g_watch_cond)
static void xt_watch_wait(int ms) {
  SleepConditionVariableSRW(&g_watch_cond, &g_watch_lock, (DWORD)ms, 0);
}
#else
static pthread_mutex_t g_watch_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_watch_cond = PTHREAD_COND_INITIALIZER;
static int g_watch_wake_pipe[2] = {-1, -1};
#define XT_WATCH_LOCK() pthread_mutex_lock(&g_watch_lock)
#define XT_WATCH_UNLOCK() pthread_mutex_unlock(&g_watch_lock)
#define XT_WATCH_BROADCAST() pthread_cond_broadcast(&g_watch_cond)
static void xt_watch_wait(int ms) {
  struct timespec deadline;
  clock_gettime(CLOCK_REALTIME, &deadline);
  deadline.tv_sec += ms / 1000;
  deadline.tv_nsec += (long)(ms % 1000) * 1000000L;
  if (deadline.tv_nsec >= 1000000000L) {
    deadline.tv_sec += 1;
    deadline.tv_nsec -= 1000000000L;
  }
  pthread_cond_timedwait(&g_watch_cond, &g_watch_lock, &deadline);
}
#endif

static int xt_watch_wake_fd(void) {
#if defined(_WIN32)
  return (int)g_watch_wake_socket;
#else
  return g_watch_wake_pipe[0];
#endif
}

static void xt_watch_wake_create(void) {
#if defined(_WIN32)
  if (g_watch_wake_socket != INVALID_SOCKET) return;
  SOCKET socket_fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (socket_fd == INVALID_SOCKET) return;
  struct sockaddr_in address;
  memset(&address, 0, sizeof(address));
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0;
  if (bind(socket_fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
    closesocket(socket_fd);
    return;
  }
  int length = (int)sizeof(address);
  if (getsockname(socket_fd, (struct sockaddr *)&address, &length) != 0 ||
      connect(socket_fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
    closesocket(socket_fd);
    return;
  }
  u_long nonBlocking = 1;
  ioctlsocket(socket_fd, FIONBIO, &nonBlocking);
  g_watch_wake_socket = socket_fd;
#else
  if (g_watch_wake_pipe[0] >= 0) return;
  if (pipe(g_watch_wake_pipe) != 0) {
    g_watch_wake_pipe[0] = -1;
    g_watch_wake_pipe[1] = -1;
    return;
  }
  for (int i = 0; i < 2; i++) {
    int flags = fcntl(g_watch_wake_pipe[i], F_GETFL, 0);
    if (flags >= 0) fcntl(g_watch_wake_pipe[i], F_SETFL, flags | O_NONBLOCK);
  }
#endif
}

static void xt_watch_wake(void) {
#if defined(_WIN32)
  if (g_watch_wake_socket == INVALID_SOCKET) return;
  char byte = 1;
  send(g_watch_wake_socket, &byte, 1, 0);
#else
  if (g_watch_wake_pipe[1] < 0) return;
  char byte = 1;
  ssize_t ignored = write(g_watch_wake_pipe[1], &byte, 1);
  (void)ignored;
#endif
}

static void xt_watch_wake_drain(void) {
#if defined(_WIN32)
  if (g_watch_wake_socket == INVALID_SOCKET) return;
  char buffer[256];
  while (recv(g_watch_wake_socket, buffer, (int)sizeof(buffer), 0) > 0) {
  }
#else
  if (g_watch_wake_pipe[0] < 0) return;
  char buffer[256];
  while (read(g_watch_wake_pipe[0], buffer, sizeof(buffer)) > 0) {
  }
#endif
}

/* Event gathered from a watcher queue, delivered after all locks are released
 * so a callback may close any watcher (including its own). */
typedef struct xt_fs_watch_delivery {
  struct xt_fs_watch_delivery *next;
  xt_fs_watch_deliver deliver;
  void *userdata;
  char *filename;
  int change;
} xt_fs_watch_delivery;

static void xt_watch_pump(void) {
  xt_watch_wake_drain();
  xt_fs_watch_delivery *deliveries = NULL;
  xt_fs_watch_delivery *deliveries_tail = NULL;
  XT_WATCH_LOCK();
  for (xt_fs_watch_backend *watch = g_watch_list; watch != NULL; watch = watch->next) {
    while (watch->head != NULL) {
      xt_fs_watch_event *event = watch->head;
      watch->head = event->next;
      if (watch->head == NULL) watch->tail = NULL;
      xt_fs_watch_delivery *delivery = (xt_fs_watch_delivery *)calloc(1, sizeof(xt_fs_watch_delivery));
      if (delivery == NULL) {
        free(event->name);
        free(event);
        continue;
      }
      delivery->deliver = watch->deliver;
      delivery->userdata = watch->userdata;
      delivery->filename = event->name;
      delivery->change = event->change;
      if (deliveries_tail != NULL) deliveries_tail->next = delivery;
      else deliveries = delivery;
      deliveries_tail = delivery;
      free(event);
    }
  }
  XT_WATCH_UNLOCK();
  while (deliveries != NULL) {
    xt_fs_watch_delivery *next = deliveries->next;
    if (deliveries->deliver != NULL) {
      deliveries->deliver(deliveries->userdata, deliveries->change ? "change" : "rename", deliveries->filename);
    }
    free(deliveries->filename);
    free(deliveries);
    deliveries = next;
  }
}

static void xt_watch_reactor(void *userdata, int events) {
  (void)userdata;
  (void)events;
  xt_watch_pump();
}

void xt_fs_watch_backend_activate(xt_fs_watch_backend *watch) {
  if (watch == NULL || watch->active) return;
  watch->active = 1;
  g_watch_active++;
  xt_watch_wake_create();
  if (!g_watch_registered && xt_watch_wake_fd() >= 0) {
    if (xt_loop_add(xt_watch_wake_fd(), XT_IO_READ, xt_watch_reactor, NULL) == 0) g_watch_registered = 1;
  }
  /* Events may have been queued while nobody was waiting; make the reactor
   * deliver them now that a consumer is attached. */
  xt_watch_wake();
}

void xt_fs_watch_backend_deactivate(xt_fs_watch_backend *watch) {
  if (watch == NULL || !watch->active) return;
  watch->active = 0;
  if (g_watch_active > 0) g_watch_active--;
  if (g_watch_active == 0 && g_watch_registered) {
    xt_loop_remove(xt_watch_wake_fd());
    g_watch_registered = 0;
  }
}

/* -- snapshots ------------------------------------------------------------- */

static void xt_watch_snapshot_free(xt_fs_watch_snapshot *snapshot) {
  for (size_t i = 0; i < snapshot->count; i++) free(snapshot->items[i].name);
  free(snapshot->items);
  snapshot->items = NULL;
  snapshot->count = 0;
  snapshot->capacity = 0;
}

static char *xt_watch_join(const char *left, const char *right) {
  size_t leftLength = strlen(left);
  size_t rightLength = strlen(right);
  int needsSeparator = leftLength > 0 && left[leftLength - 1] != '/' && left[leftLength - 1] != '\\';
  char *joined = (char *)malloc(leftLength + (needsSeparator ? 1 : 0) + rightLength + 1);
  if (joined == NULL) return NULL;
  memcpy(joined, left, leftLength);
  size_t offset = leftLength;
  if (needsSeparator) joined[offset++] = '/';
  memcpy(joined + offset, right, rightLength + 1);
  return joined;
}

/* Sub-second modification time. `xt_fs_stat_t` reports whole seconds, which
 * cannot tell two same-size writes in one second apart; the watcher compares
 * the platform's finest timestamp instead (100ns FILETIME ticks on Windows,
 * nanoseconds on POSIX). Returns 0 when the value is unavailable. */
static long long xt_watch_mtime_ticks(const char *path) {
#if defined(_WIN32)
  wchar_t *wide = xt_fs_utf8_to_wide(path);
  if (wide == NULL) return 0;
  WIN32_FILE_ATTRIBUTE_DATA data;
  BOOL ok = GetFileAttributesExW(wide, GetFileExInfoStandard, &data);
  free(wide);
  if (!ok) return 0;
  return (long long)(((unsigned long long)data.ftLastWriteTime.dwHighDateTime << 32) |
                     (unsigned long long)data.ftLastWriteTime.dwLowDateTime);
#elif defined(__APPLE__)
  struct stat info;
  if (stat(path, &info) != 0) return 0;
  return (long long)info.st_mtimespec.tv_sec * 1000000000LL + (long long)info.st_mtimespec.tv_nsec;
#else
  struct stat info;
  if (stat(path, &info) != 0) return 0;
  return (long long)info.st_mtim.tv_sec * 1000000000LL + (long long)info.st_mtim.tv_nsec;
#endif
}

static int xt_watch_snapshot_push(xt_fs_watch_snapshot *snapshot, const char *path, const char *name,
                                  const xt_fs_stat_t *info) {
  if (snapshot->count == snapshot->capacity) {
    size_t capacity = snapshot->capacity == 0 ? 16 : snapshot->capacity * 2;
    xt_fs_watch_entry *grown = (xt_fs_watch_entry *)realloc(snapshot->items, sizeof(xt_fs_watch_entry) * capacity);
    if (grown == NULL) return -1;
    snapshot->items = grown;
    snapshot->capacity = capacity;
  }
  xt_fs_watch_entry *entry = &snapshot->items[snapshot->count];
  entry->name = xt_fs_copy_cstr(name);
  if (entry->name == NULL) return -1;
  entry->mode = (unsigned int)info->st_mode;
  entry->mtime_ticks = xt_watch_mtime_ticks(path);
  entry->size = (long long)info->st_size;
  snapshot->count++;
  return 0;
}

static void xt_watch_scan_dir(xt_fs_watch_snapshot *snapshot, const char *root, const char *prefix, int depth) {
  if (depth > XT_FS_WATCH_MAX_DEPTH) return;
  xt_fs_dir dir;
  if (!xt_fs_dir_open(&dir, root)) return;
  while (xt_fs_dir_next(&dir)) {
    const char *name = xt_fs_dir_name(&dir);
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) continue;
    char *full = xt_watch_join(root, name);
    if (full == NULL) break;
    const char *relative = prefix != NULL && prefix[0] != '\0' ? NULL : name;
    char *relativePath = NULL;
    if (relative == NULL) relativePath = xt_watch_join(prefix, name);
    xt_fs_stat_t info;
    if (xt_fs_lstat_fn(full, &info) == 0) {
      xt_watch_snapshot_push(snapshot, full, relative != NULL ? relative : relativePath, &info);
      if (S_ISDIR(info.st_mode)) xt_watch_scan_dir(snapshot, full, relative != NULL ? relative : relativePath, depth + 1);
    }
    free(relativePath);
    free(full);
  }
  xt_fs_dir_close(&dir);
}

/* Take a fresh snapshot of the watched path; returns 0 (missing path included),
 * -1 only when memory ran out. */
static int xt_watch_scan(xt_fs_watch_backend *watch, xt_fs_watch_snapshot *snapshot) {
  xt_fs_stat_t info;
  if (xt_fs_stat_fn(watch->path, &info) != 0) return 0;
  if (S_ISDIR(info.st_mode)) {
    watch->is_dir = 1;
    xt_watch_scan_dir(snapshot, watch->path, "", 0);
    return 0;
  }
  watch->is_dir = 0;
  return xt_watch_snapshot_push(snapshot, watch->path, watch->base != NULL ? watch->base : watch->path, &info);
}

static const xt_fs_watch_entry *xt_watch_find(const xt_fs_watch_snapshot *snapshot, const char *name) {
  for (size_t i = 0; i < snapshot->count; i++) {
    if (strcmp(snapshot->items[i].name, name) == 0) return &snapshot->items[i];
  }
  return NULL;
}

/* -- event queue ----------------------------------------------------------- */

static void xt_watch_enqueue(xt_fs_watch_backend *watch, int change, const char *name) {
  xt_fs_watch_event *event = (xt_fs_watch_event *)calloc(1, sizeof(xt_fs_watch_event));
  if (event == NULL) return;
  event->name = xt_fs_copy_cstr(name);
  if (event->name == NULL) {
    free(event);
    return;
  }
  event->change = change;
  XT_WATCH_LOCK();
  if (watch->tail != NULL) watch->tail->next = event;
  else watch->head = event;
  watch->tail = event;
  XT_WATCH_UNLOCK();
  xt_watch_wake();
}

static void xt_watch_compare(xt_fs_watch_backend *watch, const xt_fs_watch_snapshot *previous,
                             const xt_fs_watch_snapshot *current) {
  for (size_t i = 0; i < previous->count; i++) {
    const xt_fs_watch_entry *old = &previous->items[i];
    const xt_fs_watch_entry *fresh = xt_watch_find(current, old->name);
    if (fresh == NULL) {
      xt_watch_enqueue(watch, 0, old->name);
    } else if (fresh->mtime_ticks != old->mtime_ticks || fresh->size != old->size) {
      xt_watch_enqueue(watch, 1, old->name);
    }
  }
  for (size_t i = 0; i < current->count; i++) {
    if (xt_watch_find(previous, current->items[i].name) == NULL) xt_watch_enqueue(watch, 0, current->items[i].name);
  }
}

/* -- thread ---------------------------------------------------------------- */

static void xt_watch_thread_run(xt_fs_watch_backend *watch) {
  XT_WATCH_LOCK();
  while (!watch->stop) {
    xt_watch_wait(watch->interval_ms);
    if (watch->stop) break;
    XT_WATCH_UNLOCK();
    xt_fs_watch_snapshot fresh;
    memset(&fresh, 0, sizeof(fresh));
    if (xt_watch_scan(watch, &fresh) == -1) {
      xt_watch_snapshot_free(&fresh);
      XT_WATCH_LOCK();
      continue;
    }
    xt_watch_compare(watch, &watch->snapshot, &fresh);
    xt_watch_snapshot_free(&watch->snapshot);
    watch->snapshot = fresh;
    XT_WATCH_LOCK();
  }
  XT_WATCH_UNLOCK();
  xt_watch_wake();
}

#if defined(_WIN32)
static unsigned __stdcall xt_watch_thread_entry(void *argument) {
  xt_watch_thread_run((xt_fs_watch_backend *)argument);
  return 0;
}
#else
static void *xt_watch_thread_entry(void *argument) {
  xt_watch_thread_run((xt_fs_watch_backend *)argument);
  return NULL;
}
#endif

/* -- public API ------------------------------------------------------------ */

static char *xt_watch_basename(const char *path) {
  const char *last = path;
  for (const char *cursor = path; *cursor != '\0'; cursor++) {
    if (*cursor == '/' || *cursor == '\\') last = cursor + 1;
  }
  return xt_fs_copy_cstr(last);
}

xt_fs_watch_backend *xt_fs_watch_backend_start(const char *path, int recursive, int interval_ms,
                                               xt_fs_watch_deliver deliver, void *userdata, int *error) {
  if (error != NULL) *error = 0;
  if (path == NULL) {
    if (error != NULL) *error = EINVAL;
    return NULL;
  }
  xt_fs_watch_backend *watch = (xt_fs_watch_backend *)calloc(1, sizeof(xt_fs_watch_backend));
  if (watch == NULL) {
    if (error != NULL) *error = ENOMEM;
    return NULL;
  }
  watch->path = xt_fs_copy_cstr(path);
  watch->base = xt_watch_basename(path);
  watch->recursive = recursive;
  watch->interval_ms = interval_ms > 0 ? interval_ms : XT_FS_WATCH_DEFAULT_INTERVAL_MS;
  watch->deliver = deliver;
  watch->userdata = userdata;
  if (watch->path == NULL || watch->base == NULL) {
    free(watch->path);
    free(watch->base);
    free(watch);
    if (error != NULL) *error = ENOMEM;
    return NULL;
  }
  xt_fs_stat_t info;
  if (xt_fs_stat_fn(watch->path, &info) != 0) {
    int saved = errno ? errno : ENOENT;
    free(watch->path);
    free(watch->base);
    free(watch);
    if (error != NULL) *error = saved;
    return NULL;
  }
  if (xt_watch_scan(watch, &watch->snapshot) != 0) {
    xt_watch_snapshot_free(&watch->snapshot);
    free(watch->path);
    free(watch->base);
    free(watch);
    if (error != NULL) *error = ENOMEM;
    return NULL;
  }


#if defined(_WIN32)
  uintptr_t thread = _beginthreadex(NULL, 0, xt_watch_thread_entry, watch, 0, NULL);
  if (thread == 0) {
    xt_watch_snapshot_free(&watch->snapshot);
    free(watch->path);
    free(watch->base);
    free(watch);
    if (error != NULL) *error = EAGAIN;
    return NULL;
  }
  watch->thread = (HANDLE)thread;
#else
  if (pthread_create(&watch->thread, NULL, xt_watch_thread_entry, watch) != 0) {
    xt_watch_snapshot_free(&watch->snapshot);
    free(watch->path);
    free(watch->base);
    free(watch);
    if (error != NULL) *error = EAGAIN;
    return NULL;
  }
#endif

  XT_WATCH_LOCK();
  watch->next = g_watch_list;
  g_watch_list = watch;
  XT_WATCH_UNLOCK();
  return watch;
}

void xt_fs_watch_backend_stop(xt_fs_watch_backend *watch) {
  if (watch == NULL) return;
  xt_fs_watch_backend_deactivate(watch);
  XT_WATCH_LOCK();
  watch->stop = 1;
  XT_WATCH_BROADCAST();
  XT_WATCH_UNLOCK();
#if defined(_WIN32)
  WaitForSingleObject(watch->thread, INFINITE);
  CloseHandle(watch->thread);
#else
  pthread_join(watch->thread, NULL);
#endif

  XT_WATCH_LOCK();
  if (g_watch_list == watch) {
    g_watch_list = watch->next;
  } else {
    for (xt_fs_watch_backend *cursor = g_watch_list; cursor != NULL; cursor = cursor->next) {
      if (cursor->next == watch) {
        cursor->next = watch->next;
        break;
      }
    }
  }
  xt_fs_watch_event *event = watch->head;
  while (event != NULL) {
    xt_fs_watch_event *next = event->next;
    free(event->name);
    free(event);
    event = next;
  }
  XT_WATCH_UNLOCK();

  xt_watch_snapshot_free(&watch->snapshot);
  free(watch->path);
  free(watch->base);
  free(watch);
}
