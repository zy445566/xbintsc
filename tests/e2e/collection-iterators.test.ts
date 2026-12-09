/**
 * `keys` / `values` / `entries` return iterator objects, not arrays.
 *
 * pi-tui keeps its width cache below a bound by evicting the oldest entry with
 * `widthCache.keys().next().value`. `Map.prototype.keys` used to build an array,
 * so every render threw `array has no callable method 'next'` once the cache
 * filled, which took the whole TUI down.
 */

import { it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("Collection iterators", (harness) => {
  it("steps through Map, Set and Array in insertion order like Node", () => {
    harness.expectSameOutputAsNode(`
      const map = new Map<string, number>([["a", 1], ["b", 2]]);
      const keys = map.keys();
      console.log(JSON.stringify(keys.next()), JSON.stringify(keys.next()), JSON.stringify(keys.next()));
      console.log(JSON.stringify(map.values().next()), JSON.stringify(map.entries().next()));

      const set = new Set<number>([7, 8]);
      console.log(JSON.stringify(set.values().next()), JSON.stringify(set.keys().next()));
      console.log(JSON.stringify(set.entries().next()));

      const array = [10, 20];
      console.log(JSON.stringify(array.keys().next()), JSON.stringify(array.values().next()));
      console.log(JSON.stringify(array.entries().next()), JSON.stringify(array.keys().next()));
      console.log(JSON.stringify(new Uint8Array([5, 6]).values().next()));
    `);
  });

  it("keeps iterator objects iterable and live", () => {
    harness.expectSameOutputAsNode(`
      const map = new Map<string, number>([["a", 1]]);
      const iterator = map.keys();
      map.set("b", 2);
      // An entry added after the iterator was created is still visited.
      console.log(JSON.stringify([...iterator]));
      console.log(JSON.stringify([...map.entries()]));
      console.log(JSON.stringify(Array.from(map.values())));
      console.log(JSON.stringify(Object.fromEntries(map.entries())));

      const sparse = ["x"];
      sparse.push("y");
      console.log(JSON.stringify([...sparse.keys()]));

      const collected: string[] = [];
      for (const [key, value] of map) collected.push(key + "=" + value);
      for (const key of map.keys()) collected.push(key);
      for (const index of [4, 5].keys()) collected.push("i" + index);
      console.log(collected.join(","));

      // Exhausted iterators stay done.
      const done = map.values();
      while (!done.next().done) {}
      console.log(JSON.stringify(done.next()));
    `);
  });

  it("returns iterators from Headers, Buffer and URLSearchParams", () => {
    harness.expectSameOutputAsNode(
      `
      const params = new URLSearchParams("a=1&b=2");
      console.log(JSON.stringify(params.keys().next()), JSON.stringify(params.entries().next()));

      const headers = new Headers([["x-one", "1"], ["x-two", "2"]]);
      console.log(JSON.stringify(headers.keys().next()));
      console.log(JSON.stringify([...headers.entries()].length));

      const buffer = Buffer.from("ab");
      console.log(JSON.stringify(buffer.keys().next()), JSON.stringify(buffer.values().next()));
    `,
      { extensions: true },
    );
  });
});
