/**
 * End-to-end tests for the built-in standard library (BigInt, collections, async, ...).
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end built-in library", (harness) => {
  const { runProgram, runProgramFull } = harness;

  it("supports arbitrary-precision BigInt values", () => {
    const source = `
      const a = 123456789012345678901234567890n;
      console.log(a * a);
      console.log((2n ** 100n).toString(16));
      console.log(-7n / 3n, -7n % 3n);
      console.log(~5n, 1n << 130n);
      console.log(typeof 1n, BigInt.asIntN(8, 0xFFn), BigInt.asUintN(8, 0xFFn));
      console.log("x" + 5n, 2n < 3n, 2n === 2);
    `;
    expect(runProgram(source)).toBe(
      [
        "15241578753238836750495351562536198787501905199875019052100n",
        "10000000000000000000000000",
        "-2n -1n",
        "-6n 1361129467683753853853498429727072845824n",
        "bigint -1n 255n",
        "x5 true false",
      ].join("\n"),
    );
  });

  it("provides common array and string methods", () => {
    const source = `
      const xs = [3, 1, 2];
      xs.push(4);
      const doubled = xs.map((x) => x * 2).filter((x) => x > 4);
      const total = xs.reduce((a, x) => a + x, 0);
      console.log(xs.join("-"), doubled.join(","), total, xs.includes(2), xs.indexOf(1));
      const s = "  Hello World  ";
      console.log(s.trim().toUpperCase(), s.trim().slice(0, 5), "a,b,c".split(",").join("|"));
    `;
    expect(runProgram(source)).toBe("3-1-2-4 6,8 10 true 1\nHELLO WORLD Hello a|b|c");
  });

  it("supports Math, global functions and console levels", () => {
    const source = `
      console.log(Math.max(1, 9, 4), Math.abs(-3), Math.floor(2.9), Math.pow(2, 8), Math.PI > 3.14);
      console.log(parseInt("42px"), parseFloat("2.5x"), isNaN(NaN), isFinite(1), Number("7"), String(9), Boolean(0));
      console.warn("warned");
      console.error("failed");
    `;
    const result = runProgramFull(source);
    expect(result.status).toBe(0);
    expect(result.stdout.trim()).toBe("9 3 2 256 true\n42 2.5 true true 7 9 false");
    expect(result.stderr.trim()).toBe("warned\nfailed");
  });

  it("exposes Math members as first-class values", () => {
    /* `Math` is lowered to `xt_math_call` at call sites; reading a member
     * (`const cos = Math.cos`) or destructuring it needs the object value. */
    const source = `
      const cos = Math.cos;
      const { max, sqrt, PI } = Math;
      console.log(cos(0), max(2, 7), sqrt(81), PI > 3.14);
      console.log([3, 1, 2].map(Math.abs).join(","), [1, 5, 3].sort((a, b) => b - a).join(","));
      const hypot = Math.hypot;
      console.log(hypot(3, 4), typeof Math.random);
      /* The constants are spelled out in the runtime rather than taken from the
       * CRT's M_* macros, which MSVC's <math.h> hides by default. */
      console.log(
        Math.PI === 3.141592653589793, Math.E === 2.718281828459045,
        Math.LN2 === 0.6931471805599453, Math.LN10 === 2.302585092994046,
        Math.LOG2E === 1.4426950408889634, Math.LOG10E === 0.4342944819032518,
        Math.SQRT2 === 1.4142135623730951, Math.SQRT1_2 === 0.7071067811865476
      );
    `;
    expect(runProgram(source)).toBe(
      "1 7 9 true\n3,1,2 5,3,1\n5 function\ntrue true true true true true true true",
    );
  });

  it("encodes and decodes URIs like the specification", () => {
    const source = `
      console.log(encodeURI("a/b?c=d&e#f"), encodeURIComponent("a/b?c=d&e#f"));
      console.log(encodeURI("café"), encodeURIComponent("😀 中文"));
      console.log(decodeURI("%2f%2F"), decodeURIComponent("a%23b"));
      console.log(decodeURIComponent("%C3%A9"), decodeURIComponent("%F0%9F%98%80"));
      console.log(typeof encodeURIComponent, typeof decodeURI);
      try { decodeURIComponent("%E0%80%80"); } catch (e) { console.log(String(e)); }
    `;
    expect(runProgram(source)).toBe(
      [
        "a/b?c=d&e#f a%2Fb%3Fc%3Dd%26e%23f",
        "caf%C3%A9 %F0%9F%98%80%20%E4%B8%AD%E6%96%87",
        "%2f%2F a#b",
        "é 😀",
        "function function",
        "URIError: URI malformed",
      ].join("\n"),
    );
  });

  it("exposes RegExp capture groups in exec, match, replace and split", () => {
    const source = `
      const m = "12-34".match(/(\\d+)-(\\d+)/)!;
      console.log(JSON.stringify([m[0], m[1], m[2], m.index]), Array.isArray(m), m.length);
      console.log(JSON.stringify("a1b2c3".split(/(\\d)/)));
      console.log(JSON.stringify("a1b2c3".split(/\\d/)));
      console.log("2020-01-02".replace(/(\\d+)-(\\d+)-(\\d+)/, "$3/$2/$1"));
      console.log("a1b2".replace(/(\\d)/g, "[$1]"));
      console.log("a1b2".replace(/\\d/g, (x: string) => "<" + x + ">"));
      console.log("a.b.c".search(/\\./));
      console.log(JSON.stringify("abc".split(/(?:)/)));
    `;
    expect(runProgram(source)).toBe(
      [
        '["12-34","12","34",0] true 3',
        '["a","1","b","2","c","3",""]',
        '["a","b","c",""]',
        "02/01/2020",
        "a[1]b[2]",
        "a<1>b<2>",
        "1",
        '["a","b","c"]',
      ].join("\n"),
    );
  });

  it("supports \\uXXXX and \\xHH escapes, including inside character classes", () => {
    /* The matcher is byte-oriented, so a class with a non-ASCII member must
     * match that member's whole UTF-8 sequence. Treating `\u0e33` as `u` plus
     * the hex digits silently matched ordinary letters (pi-tui's
     * normalizeTerminalOutput then rewrote every `e`/`u`/`b`/`3`/`0`). */
    const source = `
      console.log(/[\\u0e33\\u0eb3]/.test("u0e33"), /[\\u0e33\\u0eb3]/.test("\\u0eb3"));
      console.log(/\\u4e2d/.test("中"), /[\\u4e2d\\u6587]/.test("文"), /[\\u4e2d\\u6587]/.test("x"));
      console.log(/[^\\u0e33]/.test("\\u0e33"), /[^\\u0e33]/.test("\\u0eb3"));
      console.log(/[\\x41-\\x5a]/.test("M"), /[\\x41-\\x5a]/.test("m"), /\\x41/.test("A"));
      console.log("a\\u0eb3b".replace(/[\\u0e33\\u0eb3]/g, "X"));
      console.log("Trust project extensions".replace(/[\\u0e33\\u0eb3]/g, "X"));
    `;
    expect(runProgram(source)).toBe(
      [
        "false true",
        "true true false",
        "false true",
        "true false true",
        "aXb",
        "Trust project extensions",
      ].join("\n"),
    );
  });

  it("accepts any arity for Math.hypot", () => {
    /* ECMA-262 21.3.2.18: every argument participates, a NaN wins, and a
     * translation unit that only forwarded two arguments silently dropped the
     * rest (`Math.hypot(3, 4, 12)` used to be 5). */
    const source = `
      console.log(Math.hypot(3, 4), Math.hypot(3, 4, 12), Math.hypot(6, 8, 24));
      console.log(Math.hypot() === 0, Math.hypot(-5), Number.isNaN(Math.hypot(NaN, 1)));
      console.log(Math.hypot(Infinity, 1) === Infinity, Math.hypot(1e308, 1e308) > 1.4e308);
      console.log(Math.hypot(1, 2, 3).toFixed(6));
      const hypot = Math.hypot;
      console.log(hypot(6, 8), hypot(6, 8, 24));
    `;
    /* The scaled sum may differ from V8 in the last unit in the last place, so
     * values that are not exactly representable are compared as ranges /
     * rounded strings. */
    expect(runProgram(source)).toBe(
      ["5 13 26", "true 5 true", "true true", "3.741657", "10 26"].join("\n"),
    );
  });

  it("supports counted RegExp quantifiers ({n}, {n,}, {n,m})", () => {
    const source = `
      const login = /^[A-Za-z0-9_]{3,20}$/;
      console.log(login.test("abc_1"), login.test("ab"), login.test("a".repeat(21)));
      console.log(/^a{2}$/.test("aa"), /^a{2}$/.test("a"), /a{2}/.test("xaay"));
      console.log(/^a{2,}$/.test("aaaa"), /^a{2,}$/.test("a"), /^a{2,4}$/.test("aaaa"));
      console.log(/^a{2,3}?$/.test("aa"), /^\\d{3}-\\d{4}$/.test("123-4567"));
      console.log(/^(ab){2}$/.test("abab"), /^a{0}$/.test(""), /^a{0,2}$/.test("aa"));
      console.log("aa".replace(/a{2}/, "X"));
      // Malformed brace groups ({x}, {,2}) stay literal, as in JavaScript; an
      // inverted range such as {2,1} is literal too instead of a host-dependent
      // error.
      console.log(/^a{2,1}$/.test("a{2,1}"), /^a\\{$/.test("a{"), /^\\{2\\}$/.test("{2}"));
      console.log(/^a{x}$/.test("a{x}"), /^a{,2}$/.test("a{,2}"));
    `;
    expect(runProgram(source)).toBe(
      [
        "true false false",
        "true false true",
        "true false true",
        "true true",
        "true true true",
        "X",
        "true true true",
        "true true",
      ].join("\n"),
    );
  });

  it("supports the immutable array methods and Object statics", () => {
    const source = `
      const a = [3, 1, 2];
      console.log(JSON.stringify(a.toSorted((x, y) => x - y)), JSON.stringify(a));
      console.log(JSON.stringify(a.toReversed()), JSON.stringify(a));
      console.log(JSON.stringify(a.toSpliced(1, 1, 9, 9)), JSON.stringify(a));
      console.log(JSON.stringify(a.with(1, 9)), JSON.stringify(a.with(-1, 9)));
      console.log(JSON.stringify(Object.getOwnPropertyNames({ b: 1, a: 2 })));
      console.log(JSON.stringify(Object.getOwnPropertyNames([1, 2])));
      console.log(JSON.stringify(Object.groupBy([1, 2, 3, 4], (n: number) => (n % 2 === 0 ? "even" : "odd"))));
    `;
    expect(runProgram(source)).toBe(
      [
        "[1,2,3] [3,1,2]",
        "[2,1,3] [3,1,2]",
        "[3,9,9,2] [3,1,2]",
        "[3,9,2] [3,1,9]",
        '["b","a"]',
        '["0","1","length"]',
        '{"odd":[1,3],"even":[2,4]}',
      ].join("\n"),
    );
  });

  it("supports async/await and promises", () => {
    const source = `
      async function greet(name: string): Promise<string> {
        return "hello " + name;
      }
      async function main(): Promise<void> {
        const message = await greet("world");
        console.log(message);
        const all = await Promise.all([Promise.resolve(1), Promise.resolve(2)]);
        console.log(all[0] + all[1]);
        const settled = await Promise.allSettled([Promise.resolve(1), Promise.reject("no")]);
        console.log(settled[0].status, settled[1].status);
        try {
          await Promise.reject("boom");
        } catch (err) {
          console.log("caught", err);
        }
      }
      main();
      Promise.resolve(10).then((x) => console.log("then", x + 1));
    `;
    expect(runProgram(source)).toBe("hello world\nthen 11\n3\nfulfilled rejected\ncaught boom");
  });

  it("supports Map, Set, JSON and extended standard library methods", () => {
    const source = `
      const map = new Map<string, number>();
      map.set("a", 1);
      map.set("b", 2);
      const nums = new Set<number>();
      nums.add(3);
      nums.add(3);
      console.log(map.get("a"), map.size, nums.has(3), nums.size);
      const obj = { x: 1, y: [2, 3] };
      console.log(JSON.stringify(obj));
      console.log(JSON.parse('{"k":5}').k);
      console.log([3, 1, 2].sort().join(","), [1, 2, 3].find((n) => n > 1));
      console.log("abc".padStart(5, "*"), (255).toString(16), (3.14159).toFixed(2));
      console.log(Number.isInteger(3), Array.isArray([1]), Math.imul(2, 3));
    `;
    expect(runProgram(source)).toBe(
      "1 2 true 1\n{\"x\":1,\"y\":[2,3]}\n5\n1,2,3 2\n**abc ff 3.14\ntrue true 6",
    );
  });

  it("assigns array.length and spreads iterables (Map/Set/string)", () => {
    const source = `
      const a = [10, 20, 30];
      a.length = 1;
      console.log(a.length, a[0], a[1]);
      a.length = 3;
      console.log(a.length, a[1], a[2]);
      const set = new Set<string>();
      set.add("x");
      set.add("y");
      set.add("x");
      console.log([...set].length, [...set].join(","), ["a", ...set, "b"].join(","));
      const map = new Map<string, number>();
      map.set("k", 1);
      map.set("v", 2);
      console.log([...map].length, [...map].map((p) => p[0] + ":" + p[1]).join(","));
      console.log([..."abc"].length, [..."abc"].join("-"));
    `;
    expect(runProgram(source)).toBe(
      "1 10 undefined\n3 undefined undefined\n2 x,y a,x,y,b\n2 k:1,v:2\n3 a-b-c",
    );
  });

  it("iterates Map and Set with for...of", () => {
    const source = `
      const map = new Map<string, number>();
      map.set("a", 1);
      map.set("b", 2);
      let out = "";
      for (const [k, v] of map) out += k + "=" + v + ";";
      const set = new Set<number>();
      set.add(10);
      set.add(20);
      let sum = 0;
      for (const n of set) sum += n;
      console.log(out, sum);
    `;
    expect(runProgram(source)).toBe("a=1;b=2; 30");
  });

  it("advances lastIndex for global regexp exec", () => {
    const source = String.raw`
      const re = /[a-z]+/g;
      const first = re.exec("ab cd");
      console.log(first![0], re.lastIndex);
      const second = re.exec("ab cd");
      console.log(second![0], re.lastIndex);
      re.lastIndex = 0;
      console.log(re.exec("ab cd")![0], re.lastIndex);
    `;
    expect(runProgram(source)).toBe("ab 2\ncd 5\nab 2");
  });

  it("supports regex classes and multiline anchors", () => {
    const source = String.raw`
      console.log("ab_1".replace(/[\w]+/, "Y"));
      console.log("123".replace(/[\d]+/, "Y"));
      const nl = String.fromCharCode(10);
      console.log(("a" + nl + "#include <common>").replace(/^#include/m, "X").replace(/\n/g, "|"));
      const include = /^[ \t]*#include +<([\w\d./]+)>/gm;
      console.log(("a" + nl + "#include <common>" + nl + "b").replace(include,
        (match: any, name: any) => "[" + name + "]"));
    `;
    expect(runProgram(source)).toBe(
      ["Y", "Y", "a|X <common>", "a", "[common]", "b"].join("\n"),
    );
  });

  it("exposes console as a first-class object, not only a namespace", () => {
    const source = `
      const c = console;
      const { log } = console;
      log("destructured");
      c.log("read through a binding");
      const bound = console.log.bind(console);
      bound("bound");
      console.log(typeof console.log, typeof console.error);
    `;
    expect(runProgram(source)).toBe(
      ["destructured", "read through a binding", "bound", "function function"].join("\n"),
    );
  });
});

