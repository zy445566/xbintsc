/**
 * End-to-end test for `Response.body`.
 *
 * `fetch` buffers the whole response, but the platform still exposes the body
 * as a `ReadableStream`. SDKs check `response.body` before they iterate an SSE
 * response at all and abort with "Attempted to iterate over a response with no
 * body" when it is missing (the OpenAI Responses stream does exactly that).
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end compilation (Response body stream)", (harness) => {
  const { runProgram } = harness;

  it("exposes a buffered Response body as a ReadableStream", () => {
    const source = `
      const response = new Response("hello body");
      const reader = (response.body as ReadableStream<Uint8Array>).getReader();
      reader.read().then((first) => {
        console.log("first", first.done, new TextDecoder().decode(first.value));
        return reader.read();
      }).then((second) => console.log("second", second.done));
    `;
    expect(runProgram(source)).toBe(["first false hello body", "second true"].join("\n"));
  });
});
