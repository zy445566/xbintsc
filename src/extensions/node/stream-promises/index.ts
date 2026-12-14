/**
 * Node's `stream/promises` module.
 *
 * `pipeline(...)` drains the source through the transforms into the destination
 * synchronously and settles once done (`runtime/ext_node/stream/pipeline.c`).
 * `finished(stream)` settles when the stream ends, finishes or closes.
 */

import type { NodeModule } from "../module.js";
import { resolveFrom } from "../module.js";

export const streamPromisesModule: NodeModule = {
  name: "stream/promises",
  runtimeSources: () => [resolveFrom(import.meta.url, "../../../../runtime/ext_node/stream/pipeline.c")],
  builtins: () => ({
    pipeline: { symbol: "xt_node_stream_pipeline" },
  }),
  exports: () => ({
    pipeline: { symbol: "xt_node_stream_pipeline" },
    finished: { symbol: "xt_node_stream_finished" },
  }),
};
