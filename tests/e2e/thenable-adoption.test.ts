/**
 * End-to-end tests for promise resolution of thenables.
 *
 * `await` and every place that resolves a promise must follow the
 * specification's PromiseResolve: an object (or function) with a callable
 * `then` is *adopted*, never stored as the settled value. `await` used to hand
 * a thenable straight back and `xt_promise_resolve_into` only recognised
 * native promises, so `await client.responses.create(...)` on the OpenAI SDK
 * (which returns an `APIPromise`) produced `{ data: undefined }` and then
 * "value is not iterable" when the response stream was spread.
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("thenable adoption", (harness) => {
  const { runProgram, expectSameOutputAsNode } = harness;

  it("awaits the value a thenable resolves to", () => {
    const source = `
      const thenable = {
        then(resolve: (value: string) => void) {
          resolve("adopted");
        },
      };
      async function main() {
        console.log("value", await thenable);
      }
      main();
    `;
    expectSameOutputAsNode(source, { name: "thenable-await" });
  });

  it("rejects with the reason a thenable rejects with", () => {
    const source = `
      const thenable = {
        then(_resolve: (value: string) => void, reject: (reason: Error) => void) {
          reject(new Error("rejected through then"));
        },
      };
      async function main() {
        try {
          await thenable;
          console.log("unreachable");
        } catch (error) {
          console.log("caught", (error as Error).message);
        }
      }
      main();
    `;
    expectSameOutputAsNode(source, { name: "thenable-reject" });
  });

  it("adopts a thenable returned from a .then handler", () => {
    const source = `
      Promise.resolve(1)
        .then(() => ({ then: (resolve: (value: number) => void) => resolve(2) }))
        .then((value) => console.log("handler thenable", value));
      Promise.resolve(3)
        .then(() => ({ then: () => { throw new Error("from then"); } }))
        .catch((error: Error) => console.log("throwing then", error.message));
    `;
    expectSameOutputAsNode(source, { name: "thenable-handler" });
  });

  it("adopts a thenable returned by an async function", () => {
    const source = `
      async function inner() {
        return { then: (resolve: (value: string) => void) => resolve("from async") };
      }
      async function main() {
        console.log("async return", await inner());
      }
      main();
    `;
    expectSameOutputAsNode(source, { name: "thenable-async-return" });
  });

  it("follows nested thenables", () => {
    const source = `
      const nested = {
        then(resolve: (value: unknown) => void) {
          resolve({ then: (inner: (value: string) => void) => inner("nested") });
        },
      };
      async function main() {
        console.log("nested", await nested);
      }
      main();
    `;
    expectSameOutputAsNode(source, { name: "thenable-nested" });
  });

  it("runs the thenable's then before the awaiting continuation", () => {
    const source = `
      const log: string[] = [];
      const thenable = {
        then(resolve: (value: string) => void) {
          log.push("then");
          resolve("done");
        },
      };
      async function main() {
        const value = await thenable;
        log.push("after:" + value);
        console.log(log.join(","));
      }
      main();
      log.push("sync");
    `;
    expect(runProgram(source, { name: "thenable-ordering" })).toBe("sync,then,after:done");
  });

  it("rejects a promise that resolves with itself", () => {
    const source = `
      let settle: (value: unknown) => void = () => {};
      const promise = new Promise((resolve) => {
        settle = resolve;
      });
      settle(promise);
      promise.catch((error: Error) => console.log("cycle", error.message));
    `;
    expect(runProgram(source, { name: "thenable-cycle" })).toBe(
      "cycle Chaining cycle detected for promise #<Promise>",
    );
  });
});
