/**
 * Differential tests for value coercion, formatting and the built-in value methods.
 */

import { describeE2E } from "./harness.js";
import { makeDifferential } from "./differential-helpers.js";

describeE2E("differential vs Node: values", (harness) => {
  const { diff, printAll } = makeDifferential(harness);

  diff(
    "ToPrimitive coercion",
    `const lines: string[] = [];
const show = (label: string, value: unknown) => lines.push(label + "=" + String(value));
const valueOfObj = { valueOf() { return 42; } };
const valueOfSmall = { valueOf() { return 1; } };
const toStringObj = { toString() { return "T"; } };
const toStringNumber = { toString() { return 5 as any; } };
const hintObj = { [Symbol.toPrimitive](hint: string) { return "hint:" + hint; } };
show("unary-plus-empty-array", +([] as any));
show("minus-empty-array", 1 - ([] as any));
show("times-array", 2 * ([3] as any));
show("number-array", Number([5] as any));
show("number-valueOf", Number(valueOfObj));
show("plus-valueOf", (valueOfObj as any) + 1);
show("compare-valueOf", (valueOfSmall as any) < 2);
show("equals-valueOf", (valueOfObj as any) == 42);
show("string-toString", String(toStringObj));
show("string-toString-number", String(toStringNumber));
show("string-hint", String(hintObj));
show("number-hint", Number(hintObj));
show("multiply-hint", (hintObj as any) * 1);
show("date-unary", +new Date(0));
show("map-tag", String(new Map()));
show("regexp", String(/a\\/b/gi));
show("join-custom", String([toStringObj]));
console.log(lines.join("\\n"));`,
  );

  diff(
    "number formatting and coercion",
    printAll([
      "0",
      "-0",
      "1.5",
      "0.1",
      "1 / 3",
      "1e21",
      "1e-7",
      "1e-6",
      "123456789012345680000",
      "Number.MAX_SAFE_INTEGER",
      "Number.MIN_SAFE_INTEGER",
      "Number.EPSILON",
      "Infinity",
      "-Infinity",
      "NaN",
      "(1234.5678).toFixed(2)",
      "(0.000001).toFixed(7)",
      "(1e21).toFixed(2)",
      "(2.5).toFixed(0)",
      "(-2.5).toFixed(0)",
      "(123.456).toPrecision(5)",
      "(123.4).toPrecision(10)",
      "(0.0001234).toPrecision(2)",
      "(12345).toExponential()",
      "(12345).toExponential(2)",
      "(0.000123).toExponential(3)",
      "(255).toString(16)",
      "(255).toString(2)",
      "(255).toString(36)",
      "(0.5).toString(2)",
      "(0.1).toString(2)",
      "(0.25).toString(4)",
      "(0.0625).toString(16)",
      "(255.5).toString(16)",
      "(-1.5).toString(16)",
      "(NaN).toString(2)",
      "(Infinity).toString(16)",
      "String(42)",
      "String(1e21)",
      "String(1e-7)",
    ]),
  );

  diff(
    "toString radix validation",
    `const report = (radix: number): string => {
  try {
    return (5).toString(radix);
  } catch (error) {
    return (error as Error).name;
  }
};
console.log(report(1), report(37), report(0), report(2.5), report(36), report(10.9));
console.log((255).toString(36), (0.5).toString(2));`,
  );

  diff(
    "number parsing and predicates",
    printAll([
      'Number("  42  ")',
      'Number("")',
      'Number("0x1f")',
      'Number("0b101")',
      'Number("0o17")',
      'Number("abc")',
      'parseInt("42px")',
      'parseFloat("3.14abc")',
      "isNaN(NaN)",
      "isFinite(3)",
      "Number.isInteger(3)",
      "Number.isInteger(3.5)",
      "Number.isNaN(NaN)",
      "Number.isFinite(Infinity)",
      "Number.isSafeInteger(2 ** 53)",
    ]),
  );

  diff(
    "Math built-ins (direct and first-class forms)",
    printAll([
      "Math.floor(2.7)",
      "Math.floor(-2.7)",
      'Math.floor("2.5")',
      "Math.floor()",
      "Math.floor(1, 2)",
      "Math.floor(-0.5)",
      "Math.ceil(-0.2)",
      "Math.ceil(2.2)",
      "Math.round(2.5)",
      "Math.round(-2.5)",
      "Math.round(2.4999)",
      "Math.trunc(-2.7)",
      "Math.abs(-3)",
      "Math.abs(-0)",
      "Math.sign(-0)",
      "Math.sign(NaN)",
      "Math.sign(-3)",
      "Math.sqrt(9)",
      "Math.sqrt(-1)",
      "Math.cbrt(27)",
      "Math.cbrt(-27)",
      "Math.cbrt(2)",
      "Math.cbrt(0.125)",
      "Math.cbrt(1e300)",
      "Math.cbrt(5e-324)",
      "Math.pow(2, 10)",
      "Math.pow(2)",
      "Math.exp(0)",
      "Math.log(1)",
      "Math.log2(8)",
      "Math.log10(100)",
      "Math.log1p(0)",
      "Math.expm1(0)",
      "Math.sin(0)",
      "Math.cos(0)",
      "Math.tan(0)",
      "Math.asin(1)",
      "Math.acos(1)",
      "Math.atan(1)",
      "Math.atan2(1, 1)",
      "Math.hypot(3, 4)",
      "Math.fround(1.337)",
      "Math.imul(4294967295, 5)",
      "Math.imul(1.5, 2.5)",
      "Math.clz32(0)",
      "Math.clz32(1)",
      "Math.clz32()",
      "Math.min(1, 2, 3)",
      'Math.max(1, "2", 3)',
      "Math.max()",
      "Math.min(NaN, 1)",
      'Math.floor("0x10")',
      "Math.max(1, 2, 3, 4, 5)",
      "Math.max(...[1, 9, 3])",
      "typeof Math.random()",
      "(function () { const floor = Math.floor; return floor(1.9); })()",
      "(function () { const m = Math; return m.ceil(1.1); })()",
    ]),
  );

  diff(
    "abstract equality and coercion",
    printAll([
      '1 == "1"',
      '1 === "1"',
      "0 == false",
      '"" == false',
      "null == undefined",
      "null === undefined",
      "[] == false",
      "[] == 0",
      "[1] == 1",
      '[1, 2] == "1,2"',
      '{} == "[object Object]"',
      "NaN == NaN",
      '"1" == true',
      '"0" == false',
    ]),
  );

  diff(
    "arithmetic and relational operators",
    printAll([
      "[] + []",
      "[1] + [2]",
      "[1, 2] + [3]",
      '{} + ""',
      '1 + "2"',
      '"3" - 1',
      '"3" * "2"',
      "true + 1",
      "null + 1",
      "undefined + 1",
      '+ "42"',
      '+ "0x1f"',
      '+ ""',
      '+ "  12  "',
      '+ "abc"',
      "[2] < 3",
      '[1, 2] < "1,3"',
      '"10" < "9"',
      "10 < 9",
      "2 ** 10",
      "7 % 3",
      "-7 % 3",
      "1 / 0",
      "0 / 0",
    ]),
  );

  diff(
    "logical operators, bitwise and typeof",
    printAll([
      '0 || "x"',
      '"" || "y"',
      'null ?? "z"',
      'undefined ?? "w"',
      "0 ?? 5",
      "5 & 3",
      "5 | 2",
      "5 ^ 1",
      "~5",
      "1 << 4",
      "-8 >> 1",
      "-8 >>> 1",
      "typeof 1",
      'typeof "a"',
      "typeof true",
      "typeof undefined",
      "typeof null",
      "typeof {}",
      "typeof []",
      "typeof (() => 1)",
    ]),
  );

  diff(
    "string methods",
    printAll([
      '"Hello, World".length',
      '"Hello, World".toUpperCase()',
      '"Hello, World".toLowerCase()',
      '"Hello, World".indexOf("o")',
      '"Hello, World".lastIndexOf("o")',
      '"Hello, World".includes("World")',
      '"Hello, World".slice(7)',
      '"Hello, World".slice(-5)',
      '"Hello, World".substring(0, 5)',
      '"Hello, World".substr(7, 3)',
      '"a, b, c".split(", ")',
      '"Hello".replace("l", "L")',
      '"Hello".replaceAll("l", "L")',
      '"ab".repeat(3)',
      '"Hello".charAt(1)',
      '"Hello".charCodeAt(0)',
      '"  pad  ".trim()',
      '"ab".padStart(5, "-")',
      '"ab".padEnd(5, "-")',
      '"Hello".concat("!" )',
      '"a1b2c3".match(/\\d/g)',
      '"a1b2".matchAll(/[a-z](\\d)/g)',
      'Array.from("a1b2".matchAll(/\\d/g), (m) => m.index)',
      '[...("ab".matchAll(/(?:)/g))].length',
      '"a1b2c3".replace(/\\d/g, "#")',
      '"abc".at(-1)',
      '"Hello".localeCompare("World")',
      '"abc".isWellFormed()',
      '"a\\uD800b".isWellFormed()',
      'JSON.stringify("a\\uD800b".toWellFormed())',
      '"a\\uD83D\\uDE00".isWellFormed()',
    ]),
  );

  diff(
    "unicode normalization forms",
    printAll([
      '"\\u00e9".normalize("NFD")',
      '"e\\u0301".normalize("NFC")',
      '"\\uFB01".normalize("NFKC")',
      '"\\u00BD".normalize("NFKD")',
      '"\\uD55C".normalize("NFD")',
      '"\\u1112\\u1161\\u11AB".normalize("NFC")',
      '"A\\u030A\\u0301".normalize("NFC")',
      '"\\u1E69".normalize("NFD")',
      '"a\\u0315\\u0300".normalize("NFD")',
      '"\\u00A0".normalize("NFKC")',
      '"\\u212B".normalize("NFC")',
      '"\\u0958".normalize("NFD")',
      '"\\u0915\\u093C".normalize("NFC")',
      '"\\uD83D\\uDE00".normalize("NFC")',
      '"a\\uD800b".normalize("NFC")',
      '"a\\uD800\\u0301".normalize("NFC")',
      '"a\\uDC00\\uD800b".normalize("NFD")',
      '"x".normalize()',
      '"x".normalize(undefined)',
    ]),
    { requiresVendor: "utf8proc" },
  );

  diff(
    "normalize as a first-class method",
    `const normalize = "".normalize;
console.log(normalize.call("e\\u0301", "NFC") === "\\u00e9");
try {
  normalize("e\\u0301");
} catch (error) {
  console.log((error as Error) instanceof TypeError);
}`,
    { requiresVendor: "utf8proc" },
  );

  diff(
    "normalize rejects an unknown form",
    `try {
  "x".normalize("BAD");
} catch (error) {
  console.log((error as Error).name + ": " + (error as Error).message);
}
console.log("x".normalize("NFC"));`,
    { requiresVendor: "utf8proc" },
  );

  diff(
    "array methods",
    printAll([
      "[3, 1, 2].sort()",
      '["banana", "apple", "cherry"].sort()',
      "[10, 9, 100].sort()",
      "[3, 1, 2].sort((a, b) => a - b)",
      "[1, 2, 3].map((x) => x * 2)",
      "[1, 2, 3, 4].filter((x) => x % 2 === 0)",
      "[1, 2, 3].reduce((a, b) => a + b, 0)",
      "[1, 2, 3].reverse()",
      '[1, 2, 3].join("-")',
      "[1, [2, [3, [4]]]].flat(2)",
      "[1, [2, [3, [4]]]].flat(Infinity)",
      "[1, [2, [3]]].flat(1e100)",
      "[1, [2, [3]]].flat(NaN)",
      "[1, [2, [3]]].flat(-1)",
      "[1, [2, [3]]].flat(0)",
      "[1, 2, 3].flatMap((x) => [x, x])",
      "[1, 2, 3, 4].slice(1, 3)",
      "[1, 2, 3].concat([4, 5])",
      "[1, 2, 3].indexOf(2)",
      "[1, 2, 3].includes(4)",
      "[5, 3, 8].find((x) => x > 4)",
      "[1, 2, 3].some((x) => x > 2)",
      "[1, 2, 3].every((x) => x > 0)",
      "Array.isArray([])",
      "Array.from([1, 2, 3], (x) => x + 1)",
      "Array.of(1, 2, 3)",
      "[1, 2, 3].fill(0, 1)",
      "[1, 2, 3, 4].copyWithin(0, 2)",
      "[1, 2, 3].at(-1)",
      "[1, 2, 3].splice(1, 1)",
    ]),
  );

  diff(
    "binding-pattern defaults are evaluated only when the property is missing",
    `let calls = 0;
const make = () => { calls += 1; return "default"; };
const present = { a: "given" };
const { a = make() } = present;
const { b = make() } = present;
const [first = make(), second = make()] = ["given"];
const nested = { inner: { x: undefined } };
const { inner: { x = make() } } = nested;
const asAny: any = {};
const { c: renamed = make() } = asAny;
console.log([a, b, first, second, x, renamed, calls].join(","));
const fallback = { get value() { return "getter"; } };
const { value = make() } = fallback;
console.log(value, calls);
`,
  );

  diff(
    "objects, key order and JSON",
    `const o = { b: 2, a: 1, "10": "ten", "2": "two", c: 3 };
${printAll([
  "Object.keys(o)",
  "Object.values(o)",
  "Object.entries(o)",
  "JSON.stringify(o)",
  "JSON.stringify({ x: undefined, y: null, z: () => 1 })",
  "JSON.stringify([undefined, null, () => 1])",
  "JSON.stringify({ a: { b: [1, 2, { c: 3 }] } })",
  'JSON.stringify("hi")',
  "JSON.stringify(5)",
  "JSON.stringify(true)",
  "JSON.stringify(null)",
  "JSON.stringify(NaN)",
  "JSON.stringify(Infinity)",
  "JSON.stringify(undefined)",
  "Object.assign({}, o, { d: 4 })",
  "{ ...o, e: 5 }",
  '"a" in o',
  'o.hasOwnProperty("a")',
])}`,
  );
});
