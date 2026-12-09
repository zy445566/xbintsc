/**
 * Non-index keys on arrays are ordinary own properties.
 *
 * `arr[-1]` is not element -1: `ToPropertyKey` turns the numeric key into the
 * string "-1", which becomes a normal property that does not change `length`,
 * shows up in `Object.keys` / `in` / `hasOwnProperty` and can be deleted.
 *
 * jsdiff's Myers diff keeps its path table in `bestPath[diagonalPath]` and the
 * first diagonal it visits is -1, so dropping those writes made `diffLines`
 * lose its state: it never reached the end of the edit graph, returned
 * `undefined`, and `structuredPatch` propagated that to `patch.hunks`, which
 * crashed pi's edit tool with "Cannot read properties of undefined (reading
 * 'hunks')".
 */

import { it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("Array non-index properties", (harness) => {
  it("behaves like an ordinary property, as in Node", () => {
    harness.expectSameOutputAsNode(`
      const array: any = [1, 2, 3];
      array[-1] = "negative";
      array[1.5] = "fractional";
      console.log(array[-1], array[1.5], array.length, JSON.stringify(array));
      console.log(-1 in array, "1.5" in array, Object.keys(array).join(","));
      console.log(Object.prototype.hasOwnProperty.call(array, -1));
      delete array[-1];
      console.log(array[-1], -1 in array, Object.keys(array).join(","));
      // Sparse holes are a documented deviation (Object.keys lists every
      // index up to length), so only the element write is asserted here.
      const sparse: any = [];
      sparse[2] = "x";
      console.log(sparse.length, sparse[2], JSON.stringify(sparse));
    `);
  });

  it("keeps a diagonal-indexed path table intact, like jsdiff needs", () => {
    harness.expectSameOutputAsNode(`
      // The shape of jsdiff's Myers loop: a sparse array indexed by diagonal,
      // which is negative on the first edit length.
      const bestPath: any[] = [];
      const visit = (diagonal: number, value: string): void => {
        bestPath[diagonal] = value;
      };
      visit(-1, "left");
      visit(0, "center");
      visit(1, "right");
      visit(-2, "far-left");
      console.log(JSON.stringify([bestPath[-1], bestPath[0], bestPath[1], bestPath[-2]]));
      console.log(bestPath.length, Object.keys(bestPath).join(","));
      bestPath[-1] = undefined;
      console.log(bestPath[-1] === undefined, bestPath.length);
    `);
  });
});
