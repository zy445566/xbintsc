/**
 * `Map` / `Set` constructors consume arbitrary iterables, not only arrays.
 *
 * `src/lexer/token.ts` derives `KEYWORD_KINDS` with
 * `new Set(KEYWORDS.values())`. The compiled binary accepted only arrays, so
 * that set was empty, `isKeywordKind` returned false for every keyword and the
 * self-hosted compiler rejected `flags.set(...)`, `x.type`, `symbol`, ... as
 * parse errors. The fixpoint check in CI caught it; this test pins the
 * behaviour without a full bootstrap.
 */

import { it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("Collection constructors", (harness) => {
  it("consumes Map, Set, generator and custom iterables", () => {
    harness.expectSameOutputAsNode(`
      const map = new Map<string, number>([["a", 1], ["b", 2]]);

      console.log(new Set(map.values()).size, new Set(map.keys()).size);
      console.log(JSON.stringify([...new Set(map.values())]));
      console.log(new Set(map.entries()).size);
      console.log(new Set(new Set([1, 2, 2])).size);
      console.log(new Map(map).get("b"), new Map(map.entries()).get("a"));

      function* pairs() { yield ["x", 1]; yield ["y", 2]; }
      console.log(new Map(pairs()).get("y"));

      const custom: any = {
        values: [3, 4],
        index: 0,
        next: function () {
          return { value: this.values[this.index++], done: this.index > this.values.length };
        },
      };
      custom[Symbol.iterator] = function () { return this; };
      console.log(JSON.stringify([...new Set(custom)]));

      console.log(new Set("ab").size);
      console.log(new Set(null as any).size, new Map(undefined as any).size);
      try {
        new Set(42 as any);
      } catch (error) {
        console.log(error instanceof TypeError);
      }
    `);
  });
});
