/*
 * Polling file-watching backend shared by `fs.watch` / `fs.promises.watch`.
 *
 * Each watcher owns a small thread that snapshots the watched path (a file, or
 * a directory tree when `recursive` is set) and compares the new state with the
 * previous one every `interval_ms`. Differences are queued as `rename`
 * (created, removed) or `change` (contents/size/mtime) events.
 *
 * The thread only touches plain C memory. Events are queued under a lock and
 * delivered on the main thread from the reactor's wakeup callback, so the
 * consumer can build `xt_value`s and emit JavaScript events safely.
 */
#ifndef XT_NODE_FS_WATCH_BACKEND_H
#define XT_NODE_FS_WATCH_BACKEND_H

typedef struct xt_fs_watch_backend xt_fs_watch_backend;

/* `event_type` is "change" or "rename"; `filename` is relative to the watched
 * path (a directory) or the basename (a watched file). Both are borrowed for
 * the duration of the call. */
typedef void (*xt_fs_watch_deliver)(void *userdata, const char *event_type, const char *filename);

/**
 * Start watching `path`. Returns NULL and stores the errno in `error` when the
 * path cannot be watched (missing, permission denied, thread failure).
 */
xt_fs_watch_backend *xt_fs_watch_backend_start(const char *path, int recursive, int interval_ms,
                                               xt_fs_watch_deliver deliver, void *userdata, int *error);

/** Stop the thread, drop queued events and free the watcher. */
void xt_fs_watch_backend_stop(xt_fs_watch_backend *watch);

/**
 * Keep the process alive (and drain the reactor wakeup channel) while the
 * caller is waiting for events. `fs.watch` activates a watcher for its whole
 * lifetime; the `fs.promises.watch` iterator activates it only while a
 * `next()` promise is pending, so an unconsumed iterator cannot pin the
 * process. Queued events survive a deactivate/activate cycle.
 */
void xt_fs_watch_backend_activate(xt_fs_watch_backend *watch);
void xt_fs_watch_backend_deactivate(xt_fs_watch_backend *watch);

#endif /* XT_NODE_FS_WATCH_BACKEND_H */
