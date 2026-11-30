/**
 * End-to-end test for `Headers` iteration.
 *
 * The Fetch standard aliases `Symbol.iterator` to `entries`. Without it,
 * `[...headers]`, `for (const [name, value] of headers)` and
 * `Object.fromEntries(headers)` threw "value is not iterable" — which is what
 * the OpenAI SDK's request logging hit when it spread request headers.
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end compilation (Headers iteration)", (harness) => {
  const { runProgram } = harness;

  it("iterates Headers through the Fetch iteration protocol", () => {
    const source = `
      const headers = new Headers({ a: "1", b: "2" });
      console.log("spread", JSON.stringify([...headers]));
      const parts: string[] = [];
      for (const [name, value] of headers) parts.push(name + "=" + value);
      console.log("loop", parts.join("&"));
      console.log("fromEntries", JSON.stringify(Object.fromEntries(headers)));
      const iterator = (headers as unknown as { [Symbol.iterator]: () => Iterator<[string, string]> })[
        Symbol.iterator
      ]();
      console.log("next", JSON.stringify(iterator.next().value));
    `;
    expect(runProgram(source)).toBe(
      [
        'spread [["a","1"],["b","2"]]',
        "loop a=1&b=2",
        'fromEntries {"a":"1","b":"2"}',
        'next ["a","1"]',
      ].join("\n"),
    );
  });
});
