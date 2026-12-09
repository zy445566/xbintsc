/**
 * JavaScript defines several built-ins over a *sequence* (any iterable), not an
 * array. The compiled runtime used to special-case only arrays, so a Map, Set,
 * generator or custom `[Symbol.iterator]` was silently read as empty:
 * `new WeakMap(otherMap)`, `new Uint8Array(set)`, `new Headers(map)`,
 * `new URLSearchParams(generator)`, `Promise.all(set)` and
 * `Readable.from(generator)` all produced nothing instead of their contents.
 *
 * These are the same class of bug that broke the self-hosted compiler through
 * `new Set(KEYWORDS.values())`, so each consumer is pinned against Node here.
 */

import { it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("Iterable built-ins", (harness) => {
  it("builds WeakMap and WeakSet from any iterable of entries", () => {
    harness.expectSameOutputAsNode(`
      const key = { id: "k" };

      const fromMap = new WeakMap(new Map<any, any>([[key, 7]]) as any);
      const fromGenerator = new WeakMap((function* () {
        yield [key, 9];
      })() as any);
      console.log(fromMap.get(key), fromGenerator.get(key));

      const setFromSet = new WeakSet(new Set<any>([key]) as any);
      const setFromGenerator = new WeakSet((function* () {
        yield key;
      })() as any);
      console.log(setFromSet.has(key), setFromGenerator.has(key));
    `);
  });

  it("builds typed arrays from iterables, preferring the iterator over length", () => {
    harness.expectSameOutputAsNode(`
      console.log([...new Uint8Array(new Set([1, 2, 3]) as any)].join(","));
      console.log([...new Uint8Array((function* () {
        yield 4;
        yield 5;
      })() as any)].join(","));
      console.log([...Uint8Array.from(new Set([6, 7]) as any)].join(","));

      // An object with both \`length\` and an iterator is iterated, not sized.
      const both: any = { length: 0 };
      both[Symbol.iterator] = function* () { yield 8; yield 9; };
      console.log([...new Uint8Array(both)].join(","));

      // \`from\` maps during construction and passes \`(value, index)\` only.
      const mapped = Uint8Array.from(new Set([1, 2]) as any, (value: number, index: number) =>
        value + index);
      console.log([...mapped].join(","));
    `);
  });

  it("builds Headers and URLSearchParams from iterables of pairs", () => {
    harness.expectSameOutputAsNode(`
      console.log(JSON.stringify([...new Headers(new Map([["a", "1"]]) as any).entries()]));
      console.log(JSON.stringify([...new Headers((function* () {
        yield ["b", "2"];
      })() as any).entries()]));

      console.log(new URLSearchParams(new Map([["a", "1"]]) as any).toString());
      console.log(new URLSearchParams((function* () {
        yield ["b", "2"];
      })() as any).toString());
    `);
  });

  it("runs Promise combinators over iterables and rejects non-iterables", () => {
    harness.expectSameOutputAsNode(`
      async function main() {
        console.log(JSON.stringify(await Promise.all(new Set([1, 2]) as any)));
        console.log(JSON.stringify(await Promise.all((function* () {
          yield Promise.resolve(3);
          yield 4;
        })() as any)));

        const settled = await Promise.allSettled(new Set([Promise.resolve(5), Promise.reject("no")]) as any);
        console.log(JSON.stringify(settled));

        try { await Promise.all(null as any); }
        catch (error: any) { console.log("all-null", error.constructor.name); }

        try { await Promise.any([]); }
        catch (error: any) { console.log("any-empty", error.constructor.name, error.errors.length, error.message); }

        // An empty race never settles, and a pending promise does not keep the
        // process alive; only "after" is printed.
        Promise.race([]).then(() => console.log("settled"));
        console.log("after");
      }
      main();
    `);
  });

  it("destructures any iterable through the iteration protocol", () => {
    harness.expectSameOutputAsNode(`
      const [a, b] = new Set([1, 2]);
      console.log(a, b);

      const [[key, value]] = new Map([["x", 1]]);
      console.log(key, value);

      const [head, ...tail] = "😀ab";
      console.log(head, JSON.stringify(tail));

      // A hole consumes one element; a missing element takes its default.
      const [, second = 9] = new Set([5]);
      console.log(second);

      let first: any;
      let rest: any;
      [first, ...rest] = new Set([7, 8, 9]);
      console.log(first, JSON.stringify(rest));
    `);
  });

  it("exposes a callable [Symbol.iterator] on Map, Set, strings and typed arrays", () => {
    harness.expectSameOutputAsNode(`
      // for...of uses the internal protocol, so only this direct form showed
      // that the well-known symbol was missing (calling it threw "not a
      // function").
      console.log(JSON.stringify((new Map([["a", 1]]) as any)[Symbol.iterator]().next()));
      console.log(JSON.stringify((new Set([2]) as any)[Symbol.iterator]().next()));
      console.log(JSON.stringify((new Uint8Array([3]) as any)[Symbol.iterator]().next()));
      const text: any = "ab";
      console.log(JSON.stringify(text[Symbol.iterator]().next()));
      function* numbers() { yield 4; }
      console.log(JSON.stringify((numbers() as any)[Symbol.iterator]().next()));
      // The operator must see the C-level method too.
      console.log(Symbol.iterator in (new Map() as any));
      console.log(Symbol.iterator in (new Set() as any));
      console.log(Symbol.iterator in [1]);

      // Prototype method values can be uncurried, like bind(map).
      console.log(typeof (Map as any).prototype[Symbol.iterator]);
      const uncurried = (Map as any).prototype[Symbol.iterator].call(new Map([["u", 6]]));
      console.log(JSON.stringify(uncurried.next()));
      const stringIterator = (String as any).prototype[Symbol.iterator].call("ab");
      console.log(JSON.stringify(stringIterator.next()));
    `);
  });

  it("streams any synchronous iterable through Readable.from", () => {
    harness.expectSameOutputAsNode(
      `
      import { Readable } from "node:stream";

      function collect(label: string, stream: any) {
        const out: any[] = [];
        stream.on("data", (chunk: any) => out.push(chunk));
        stream.on("end", () => console.log(label, JSON.stringify(out)));
      }

      // Node emits a string as one chunk, not one chunk per character.
      collect("string", Readable.from("ab"));
      collect("set", Readable.from(new Set([1, 2])));
      collect("generator", Readable.from((function* () {
        yield 3;
        yield 4;
      })()));
    `,
      { extensions: true },
    );
  });
});
