/**
 * End-to-end test for the web constructors exposed through `globalThis`.
 *
 * `TextDecoder`, `TextEncoder`, `URL` and `URLSearchParams` had code-generator
 * support for the bare name (`new TextDecoder()`), but the global object did
 * not carry them, so `globalThis.TextDecoder` was `undefined` and
 * `new globalThis.TextDecoder()` threw "is not a constructor". SDKs reach the
 * text codec through `globalThis` (`new globalThis.TextDecoder()` in the OpenAI
 * SDK's `decodeUTF8`), so the names must be first-class constructor values.
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end compilation (web global constructors)", (harness) => {
  const { runProgram } = harness;

  it("exposes the text codec and URL constructors through globalThis", () => {
    const source = `
      console.log("types", typeof globalThis.TextDecoder, typeof globalThis.TextEncoder, typeof globalThis.URL);
      const Decoder = globalThis.TextDecoder;
      console.log("decode", new Decoder().decode(new TextEncoder().encode("h\u00e9llo")));
      const url = new URL("https://example.com/a/b?c=1");
      console.log("url", url.pathname, url.searchParams.get("c"));
    `;
    expect(runProgram(source)).toBe(
      ["types function function function", "decode h\u00e9llo", "url /a/b 1"].join("\n"),
    );
  });
});
