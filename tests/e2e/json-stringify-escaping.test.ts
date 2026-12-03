/**
 * `JSON.stringify` must escape object keys exactly like string values
 * (QuoteJSONString). Keys used to be concatenated straight between the quotes,
 * so `{ "\\a": 1 }` serialized to the invalid `{"\a": 1}` and a key containing
 * `"` produced unparseable JSON. Both the plain walk and the replacer walk are
 * covered.
 */

import { it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("JSON.stringify escaping", (harness) => {
  it("escapes object keys the same way as string values", () => {
    harness.expectSameOutputAsNode(`
      const slash = String.fromCharCode(92);
      const data: any = {};
      data[slash + "a"] = 1;
      data['q"uote'] = 2;
      data["tab\\there"] = 3;
      data["line\\nbreak"] = 4;
      data["\\u0001ctrl"] = 5;
      data["plain"] = "v\\\\x\\"y\\n";

      console.log(JSON.stringify(data));
      console.log(JSON.stringify(data, null, 2));
      console.log(JSON.stringify(data, [slash + "a", "plain"]));
      console.log(JSON.stringify([data]));
      console.log(JSON.stringify(["back\\\\slash", 'q"uote', "\\u0001"]));
      console.log(JSON.parse(JSON.stringify(data))["plain"]);
    `);
  });
});
