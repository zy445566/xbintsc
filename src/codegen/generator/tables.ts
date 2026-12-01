/**
 * Static tables and small pure helpers used by the LLVM generator.
 */

import {
  AssignmentOperator,
  BinaryOperator,
  SyntaxKind,
  type Node,
} from "../../ast/nodes.js";

/**
 * True when a `try` frame must be saved with `_setjmpex` rather than `_setjmp`.
 *
 * 64-bit Windows on ARM has no `_setjmp`: the UCRT declares `setjmp` as
 * `_setjmpex(buf, sponentry)` there, so the linker expects `_setjmpex` (with the
 * caller's stack pointer at entry, `llvm.sponentry`, instead of its frame
 * pointer). clang lowers a C `setjmp` on this target to exactly that pair.
 * Checked at code-generation time because xbintsc builds for its own host.
 */
export function requiresSetjmpex(platform: string, arch: string): boolean {
  return platform === "win32" && arch === "arm64";
}

/**
 * Built-in constructors usable on the right of `instanceof`, mapped to the id
 * `xt_instance_of_builtin` expects. Keep in sync with the `XT_INSTANCE_*` enum
 * in `runtime/xt_builtins.c`; the typed-array ids follow the runtime's
 * `XT_TA_*` order (Uint8Array first).
 */
export const BUILTIN_INSTANCEOF: Readonly<Record<string, number>> = {
  Array: 0,
  Object: 1,
  Function: 2,
  Map: 3,
  Set: 4,
  Date: 5,
  RegExp: 6,
  Promise: 7,
  WeakMap: 8,
  WeakSet: 9,
  WeakRef: 10,
  Uint8Array: 16,
  Int8Array: 17,
  Uint8ClampedArray: 18,
  Uint16Array: 19,
  Int16Array: 20,
  Uint32Array: 21,
  Int32Array: 22,
  Float32Array: 23,
  Float64Array: 24,
  ReadableStream: 11,
  WritableStream: 12,
  TransformStream: 13,
  TextEncoderStream: 14,
  TextDecoderStream: 15,
};

export const BINARY_RUNTIME: Record<string, string | undefined> = {
  [BinaryOperator.Add]: "xt_add",
  [BinaryOperator.Subtract]: "xt_sub",
  [BinaryOperator.Multiply]: "xt_mul",
  [BinaryOperator.Divide]: "xt_div",
  [BinaryOperator.Remainder]: "xt_mod",
  [BinaryOperator.Exponent]: "xt_pow",
  [BinaryOperator.LessThan]: "xt_lt",
  [BinaryOperator.LessThanEquals]: "xt_le",
  [BinaryOperator.GreaterThan]: "xt_gt",
  [BinaryOperator.GreaterThanEquals]: "xt_ge",
  [BinaryOperator.EqualsEquals]: "xt_eq",
  [BinaryOperator.ExclamationEquals]: "xt_ne",
  [BinaryOperator.EqualsEqualsEquals]: "xt_seq",
  [BinaryOperator.ExclamationEqualsEquals]: "xt_sne",
  [BinaryOperator.Ampersand]: "xt_bit_and",
  [BinaryOperator.Bar]: "xt_bit_or",
  [BinaryOperator.Caret]: "xt_bit_xor",
  [BinaryOperator.LessThanLessThan]: "xt_shl",
  [BinaryOperator.GreaterThanGreaterThan]: "xt_shr",
  [BinaryOperator.GreaterThanGreaterThanGreaterThan]: "xt_ushr",
  [BinaryOperator.In]: "xt_in",
  [BinaryOperator.InstanceOf]: "xt_instance_of",
};

export const CONSOLE_METHODS: Record<string, string> = {
  log: "xt_console_log",
  info: "xt_console_info",
  warn: "xt_console_warn",
  error: "xt_console_error",
  dir: "xt_console_dir",
  trace: "xt_console_trace",
  assert: "xt_console_assert",
  count: "xt_console_count",
  countReset: "xt_console_count_reset",
  group: "xt_console_group",
  groupEnd: "xt_console_group_end",
  table: "xt_console_table",
  time: "xt_console_time",
  timeEnd: "xt_console_time_end",
  timeLog: "xt_console_time_log",
};

export const MATH_FUNCTIONS = new Set<string>([
  "abs", "floor", "ceil", "round", "trunc", "sqrt", "cbrt", "pow", "exp", "log", "log2", "log10",
  "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "hypot", "sign", "random", "min", "max",
  "log1p", "expm1", "sinh", "cosh", "tanh", "asinh", "acosh", "atanh", "fround", "imul", "clz32",
]);

export const MATH_CONSTANTS: Record<string, number> = {
  PI: Math.PI,
  E: Math.E,
  LN2: Math.LN2,
  LN10: Math.LN10,
  LOG2E: Math.LOG2E,
  LOG10E: Math.LOG10E,
  SQRT2: Math.SQRT2,
  SQRT1_2: Math.SQRT1_2,
};

/** Read-only numeric constants exposed on the global `Number` namespace. */
export const NUMBER_CONSTANTS = new Set<string>([
  "MAX_SAFE_INTEGER",
  "MIN_SAFE_INTEGER",
  "MAX_VALUE",
  "MIN_VALUE",
  "EPSILON",
  "POSITIVE_INFINITY",
  "NEGATIVE_INFINITY",
  "NaN",
]);

/** The Error family. Each name is a first-class constructor: usable with `new`,
 * as a value (`instanceof`, `typeof`) and as a superclass (`extends TypeError`).
 * All map to runtime constructors with signature `(i32, i64*)`. */
export const ERROR_CONSTRUCTORS: Record<string, string> = {
  Error: "xt_error_ctor",
  TypeError: "xt_type_error_ctor",
  RangeError: "xt_range_error_ctor",
  SyntaxError: "xt_syntax_error_ctor",
  ReferenceError: "xt_reference_error_ctor",
  EvalError: "xt_eval_error_ctor",
  URIError: "xt_uri_error_ctor",
  AggregateError: "xt_aggregate_error_ctor",
};

export function isErrorFamily(name: string): boolean {
  return ERROR_CONSTRUCTORS[name] !== undefined;
}

export const GLOBAL_FUNCTIONS: Record<string, string> = {
  parseInt: "xt_parse_int",
  parseFloat: "xt_parse_float",
  isNaN: "xt_is_nan",
  isFinite: "xt_is_finite",
  encodeURIComponent: "xt_encode_uri_component",
  encodeURI: "xt_encode_uri",
  decodeURIComponent: "xt_decode_uri_component",
  decodeURI: "xt_decode_uri",
  btoa: "xt_btoa",
  atob: "xt_atob",
  setTimeout: "xt_set_timeout",
  clearTimeout: "xt_clear_timeout",
  setInterval: "xt_set_interval",
  clearInterval: "xt_clear_interval",
  setImmediate: "xt_set_immediate",
  clearImmediate: "xt_clear_immediate",
  queueMicrotask: "xt_queue_microtask",
  structuredClone: "xt_structured_clone",
  fetch: "xt_fetch",
  __xt_defer: "xt_defer_module",
  Number: "xt_number_ctor",
  String: "xt_string_ctor",
  Boolean: "xt_boolean_ctor",
  BigInt: "xt_bigint_ctor",
  Symbol: "xt_symbol",
  ...ERROR_CONSTRUCTORS,
};

/** Global functions that are also usable as first-class values, each mapped to
 * a runtime trampoline with the closure ABI. */
export const BUILTIN_FUNCTION_VALUES: Record<string, string> = {
  parseInt: "xt_builtin_value_parseInt",
  parseFloat: "xt_builtin_value_parseFloat",
  isNaN: "xt_builtin_value_isNaN",
  isFinite: "xt_builtin_value_isFinite",
  encodeURIComponent: "xt_builtin_value_encodeURIComponent",
  encodeURI: "xt_builtin_value_encodeURI",
  decodeURIComponent: "xt_builtin_value_decodeURIComponent",
  decodeURI: "xt_builtin_value_decodeURI",
  setTimeout: "xt_builtin_value_setTimeout",
  clearTimeout: "xt_builtin_value_clearTimeout",
  setInterval: "xt_builtin_value_setInterval",
  clearInterval: "xt_builtin_value_clearInterval",
  setImmediate: "xt_builtin_value_setImmediate",
  clearImmediate: "xt_builtin_value_clearImmediate",
  queueMicrotask: "xt_builtin_value_queueMicrotask",
  structuredClone: "xt_builtin_value_structuredClone",
  fetch: "xt_builtin_value_fetch",
  Number: "xt_builtin_value_number",
  String: "xt_builtin_value_string",
  Boolean: "xt_builtin_value_boolean",
  BigInt: "xt_builtin_value_bigint",
  Symbol: "xt_builtin_value_symbol",
};

/** Typed-array globals: constructor, static dispatcher and element width. */
export const TYPED_ARRAYS: Record<string, { ctor: string; static: string; bytes: number }> = {
  Uint8Array: { ctor: "xt_ta_u8_ctor", static: "xt_ta_u8_static", bytes: 1 },
  Int8Array: { ctor: "xt_ta_i8_ctor", static: "xt_ta_i8_static", bytes: 1 },
  Uint8ClampedArray: { ctor: "xt_ta_u8c_ctor", static: "xt_ta_u8c_static", bytes: 1 },
  Uint16Array: { ctor: "xt_ta_u16_ctor", static: "xt_ta_u16_static", bytes: 2 },
  Int16Array: { ctor: "xt_ta_i16_ctor", static: "xt_ta_i16_static", bytes: 2 },
  Uint32Array: { ctor: "xt_ta_u32_ctor", static: "xt_ta_u32_static", bytes: 4 },
  Int32Array: { ctor: "xt_ta_i32_ctor", static: "xt_ta_i32_static", bytes: 4 },
  Float32Array: { ctor: "xt_ta_f32_ctor", static: "xt_ta_f32_static", bytes: 4 },
  Float64Array: { ctor: "xt_ta_f64_ctor", static: "xt_ta_f64_static", bytes: 8 },
};

const TYPED_ARRAY_CTORS: Record<string, string> = {
  Uint8Array: "xt_ta_u8_ctor",
  Int8Array: "xt_ta_i8_ctor",
  Uint8ClampedArray: "xt_ta_u8c_ctor",
  Uint16Array: "xt_ta_u16_ctor",
  Int16Array: "xt_ta_i16_ctor",
  Uint32Array: "xt_ta_u32_ctor",
  Int32Array: "xt_ta_i32_ctor",
  Float32Array: "xt_ta_f32_ctor",
  Float64Array: "xt_ta_f64_ctor",
};
const TYPED_ARRAY_STATICS: Record<string, string> = {
  Uint8Array: "xt_ta_u8_static",
  Int8Array: "xt_ta_i8_static",
  Uint8ClampedArray: "xt_ta_u8c_static",
  Uint16Array: "xt_ta_u16_static",
  Int16Array: "xt_ta_i16_static",
  Uint32Array: "xt_ta_u32_static",
  Int32Array: "xt_ta_i32_static",
  Float32Array: "xt_ta_f32_static",
  Float64Array: "xt_ta_f64_static",
};

/** Global namespaces whose static methods map to runtime dispatchers. */
export const NAMESPACE_STATICS: Record<string, string> = {
  Math: "xt_math_call",
  JSON: "xt_json",
  Array: "xt_array_static",
  Object: "xt_object_static",
  Number: "xt_number_static",
  String: "xt_string_static",
  BigInt: "xt_bigint_static",
  Symbol: "xt_symbol_static",
  Date: "xt_date_static",
  crypto: "xt_crypto_static",
  WebAssembly: "xt_webassembly_static",
  Promise: "xt_promise_static",
  Reflect: "xt_reflect_call",
  ArrayBuffer: "xt_array_buffer_static",
  path: "xt_path_static",
  os: "xt_os_static",
  process: "xt_process_call",
  performance: "xt_performance_call",
  Buffer: "xt_buffer_static",
  stream: "xt_stream_static",
  Readable: "xt_stream_static",
  Writable: "xt_stream_static",
  Duplex: "xt_stream_static",
  Transform: "xt_stream_static",
  PassThrough: "xt_stream_static",
  AbortSignal: "xt_abort_signal_static",
  net: "xt_net_static",
  dgram: "xt_dgram_static",
  http: "xt_http_static",
  events: "xt_events_static",
  util: "xt_util_static",
  querystring: "xt_querystring_static",
  assert: "xt_assert_static",
  diagnostics_channel: "xt_diagnostics_channel_static",
  ...TYPED_ARRAY_STATICS,
};

/** The well-known symbols exposed as properties of the `Symbol` namespace. */
export const SYMBOL_WELL_KNOWN = new Set<string>([
  "asyncIterator",
  "hasInstance",
  "isConcatSpreadable",
  "iterator",
  "match",
  "matchAll",
  "replace",
  "search",
  "species",
  "split",
  "toPrimitive",
  "toStringTag",
  "unscopables",
]);

/** Namespaces that also exist as a first-class object value (`Math.cos`). */
export const NAMESPACE_VALUES: Record<string, string> = {
  Math: "xt_math_object",
  JSON: "xt_json_object",
  crypto: "xt_crypto_object",
  WebAssembly: "xt_webassembly_object",
  Intl: "xt_intl_object", Reflect: "xt_reflect_object",
  /* A value so optional chains (`import.meta?.build`) and aliasing work. */
  "import.meta": "xt_import_meta_object",
};

/** Web-platform globals recognized for type checking but not implemented: they
 *  lower to `undefined` and fail at run time, not as an unknown name. */
export const WEB_GLOBALS: ReadonlySet<string> = new Set<string>([
  "globalThis",
  "FormData",
  "Blob",
  "Request",
  "EventTarget",
]);

/** Namespace identifiers whose property access maps to a runtime getter. */
export const NAMESPACE_PROPERTIES: Record<string, string> = {
  process: "xt_process_get",
  "import.meta": "xt_import_meta",
  Symbol: "xt_symbol_get",
  performance: "xt_performance_get",
  crypto: "xt_crypto_get",
};

/** Global constructors called as `new X(...)` (all have signature `(i32, i64*)`). */
export const CTOR_FUNCTIONS: Record<string, string> = {
  Array: "xt_array_ctor",
  Map: "xt_map_ctor",
  Set: "xt_set_ctor",
  WeakMap: "xt_weak_map_ctor",
  WeakSet: "xt_weak_set_ctor",
  WeakRef: "xt_weak_ref_ctor",
  FinalizationRegistry: "xt_finalization_registry_ctor",
  Date: "xt_date_ctor",
  RegExp: "xt_regexp_ctor",
  Promise: "xt_promise_ctor",
  Buffer: "xt_buffer_ctor",
  Readable: "xt_readable_ctor",
  Writable: "xt_writable_ctor",
  Duplex: "xt_duplex_ctor",
  Transform: "xt_transform_ctor",
  PassThrough: "xt_pass_through_ctor",
  Socket: "xt_net_socket_ctor",
  Server: "xt_net_server_ctor",
  EventEmitter: "xt_event_emitter_ctor",
  URL: "xt_url_ctor",
  URLSearchParams: "xt_url_search_params_ctor",
  TextEncoder: "xt_text_encoder_ctor",
  TextDecoder: "xt_text_decoder_ctor",
  ReadableStream: "xt_readable_stream_ctor",
  WritableStream: "xt_writable_stream_ctor",
  TransformStream: "xt_transform_stream_ctor",
  CountQueuingStrategy: "xt_count_queuing_strategy_ctor",
  ByteLengthQueuingStrategy: "xt_byte_length_queuing_strategy_ctor",
  TextEncoderStream: "xt_text_encoder_stream_ctor",
  TextDecoderStream: "xt_text_decoder_stream_ctor",
  ArrayBuffer: "xt_array_buffer_ctor",
  DataView: "xt_data_view_ctor",
  DOMException: "xt_dom_exception_ctor",
  AbortController: "xt_abort_controller_ctor",
  AbortSignal: "xt_abort_signal_ctor",
  Headers: "xt_headers_ctor",
  Response: "xt_response_ctor",
  Proxy: "xt_proxy_ctor",
  ...ERROR_CONSTRUCTORS,
  ...TYPED_ARRAY_CTORS,
};

/**
 * Built-in constructors that are also ordinary first-class values. The codegen
 * lowers a bare reference (`const A = Array`) to `xt_builtin_constructor`, which
 * returns a cached function with `name`/`length`, a `prototype` and the
 * constructor's statics (`A.isArray`, `A.from`, ...).
 */
export const FIRST_CLASS_CONSTRUCTORS = new Set<string>([
  "Array",
  "Object",
  "Function",
  "Map",
  "Set",
  "WeakMap",
  "WeakSet",
  "WeakRef",
  "FinalizationRegistry",
  "Date",
  "RegExp",
  "Promise",
  ...Object.keys(TYPED_ARRAYS),
  ...Object.keys(ERROR_CONSTRUCTORS),
  "Number",
  "String",
  "Boolean",
  "BigInt",
  "Symbol",
  "ReadableStream",
  "WritableStream",
  "TransformStream",
  "CountQueuingStrategy",
  "ByteLengthQueuingStrategy",
  "TextEncoderStream", "TextDecoderStream",
  "AbortController", "AbortSignal", "Headers", "Response",
  "TextEncoder", "TextDecoder", "URL", "URLSearchParams",
  "ArrayBuffer",
  "DataView",
  "DOMException", "Proxy",
]);

export const BUILTIN_METHODS = new Set<string>([
  "push", "pop", "shift", "unshift", "join", "slice", "indexOf", "includes", "map", "forEach", "filter",
  "reduce", "concat", "reverse", "charAt", "charCodeAt", "substring", "substr", "split", "toUpperCase",
  "toLowerCase", "trim", "replace", "repeat", "startsWith", "endsWith",
]);

export const ASSIGNMENT_OPERATORS = new Set<string>([
  "=",
  "+=",
  "-=",
  "*=",
  "/=",
  "%=",
  "**=",
  "<<=",
  ">>=",
  ">>>=",
  "&=",
  "|=",
  "^=",
  "&&=",
  "||=",
  "??=",
]);

export function isAssignmentOperator(operator: string): boolean {
  return ASSIGNMENT_OPERATORS.has(operator);
}

export function compoundToBinary(operator: AssignmentOperator): BinaryOperator {
  const text = operator.slice(0, -1);
  return text as BinaryOperator;
}

export function propertyNameText(name: Node): string {
  switch (name.kind) {
    case SyntaxKind.Identifier:
    case SyntaxKind.PrivateIdentifier:
      return (name as unknown as { text: string }).text;
    case SyntaxKind.StringLiteral:
      return (name as unknown as { value: string }).value;
    case SyntaxKind.NumericLiteral:
      return String((name as unknown as { value: number }).value);
    default:
      return "";
  }
}

/** Human readable syntax kind for diagnostics (const enums have no reverse map). */
export function kindName(kind: number): string {
  const entry = KIND_NAMES.get(kind);
  return entry ?? String(kind);
}

export const KIND_NAMES = new Map<number, string>([
  [SyntaxKind.CallExpression, "call expression"],
  [SyntaxKind.NewExpression, "new expression"],
  [SyntaxKind.ClassDeclaration, "class declaration"],
  [SyntaxKind.ClassExpression, "class expression"],
  [SyntaxKind.EnumDeclaration, "enum declaration"],
  [SyntaxKind.SwitchStatement, "switch statement"],
  [SyntaxKind.TryStatement, "try statement"],
  [SyntaxKind.SpreadElement, "spread element"],
  [SyntaxKind.ThisKeyword, "this expression"],
  [SyntaxKind.RegularExpressionLiteral, "regular expression"],
  [SyntaxKind.TaggedTemplateExpression, "tagged template"],
  [SyntaxKind.DeleteExpression, "delete expression"],
  [SyntaxKind.AwaitExpression, "await expression"],
  [SyntaxKind.YieldExpression, "yield expression"],
  [SyntaxKind.ModuleDeclaration, "namespace declaration"],
]);

/**
 * The UTF-8 bytes of one code point, which must be an ASCII byte or a Unicode
 * scalar (`0..0x10ffff`, not a surrogate). Encoded by hand rather than with
 * `String.fromCharCode`/`String.fromCodePoint`, which a self-hosted build would
 * run through the runtime and encode a second time.
 */
export function codePointBytes(code: number): number[] {
  if (code < 0x80) return [code];
  if (code < 0x800) return [0xc0 | (code >> 6), 0x80 | (code & 0x3f)];
  if (code < 0x10000) return [0xe0 | (code >> 12), 0x80 | ((code >> 6) & 0x3f), 0x80 | (code & 0x3f)];
  return [
    0xf0 | (code >> 18),
    0x80 | ((code >> 12) & 0x3f),
    0x80 | ((code >> 6) & 0x3f),
    0x80 | (code & 0x3f),
  ];
}

/**
 * The bytes a string literal stands for.
 *
 * A compiled string is a sequence of UTF-8 bytes (`"é".length` is 1 and
 * `"😀".length` is 4 - see doc/ai/language-support.md). The text reaching this
 * point is whatever a host's strings are, and both shapes have to produce the
 * same bytes:
 *
 * - a UTF-16 host decodes a file into characters, so `é` is one code unit
 *   (0xe9) and has to be encoded here;
 * - the self-hosted runtime has no UTF-8 decoder, so `readFileSync` hands over
 *   a file's bytes, and `é` is already `c3 a9`. Encoding that again is what
 *   turned the three bytes of `—` into six and broke the self-hosting fixpoint.
 *
 * A code unit above 0xff can only be text, so its presence settles which shape
 * this is: text is encoded (once), and text that is already a byte sequence is
 * emitted as it is. A source file read on either host therefore lands on the
 * same bytes, which is what the fixpoint needs.
 */
export function utf8Bytes(text: string): number[] {
  if (!hasMultiByteUnit(text)) {
    const bytes: number[] = [];
    for (let index = 0; index < text.length; index++) bytes.push(text.charCodeAt(index) & 0xff);
    return combineSurrogateBytes(bytes);
  }
  const bytes: number[] = [];
  const length = text.length;
  for (let index = 0; index < length; index++) {
    let code = text.charCodeAt(index);
    if (code >= 0xd800 && code <= 0xdbff && index + 1 < length) {
      const low = text.charCodeAt(index + 1);
      if (low >= 0xdc00 && low <= 0xdfff) {
        code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
        index++;
      }
    }
    for (const byte of codePointBytes(code)) bytes.push(byte);
  }
  return bytes;
}

/** Whether any code unit is above one byte, which means text, not bytes. */
function hasMultiByteUnit(text: string): boolean {
  for (let index = 0; index < text.length; index++) {
    if (text.charCodeAt(index) > 0xff) return true;
  }
  return false;
}

/**
 * Join adjacent WTF-8 surrogate halves into one four-byte sequence.
 *
 * A literal such as `"\uD83D\uDE00"` scans to two separate three-byte
 * escapes. JavaScript's string value is one code point, so the emitted bytes
 * must be the four-byte UTF-8 form (and a lone escape must stay three bytes,
 * which is why this runs after scanning rather than per escape).
 */
function combineSurrogateBytes(bytes: number[]): number[] {
  const out: number[] = [];
  for (let index = 0; index < bytes.length; index++) {
    if (
      index + 5 < bytes.length &&
      bytes[index] === 0xed &&
      bytes[index + 1]! >= 0xa0 &&
      bytes[index + 1]! <= 0xaf &&
      bytes[index + 2]! >= 0x80 &&
      bytes[index + 2]! <= 0xbf &&
      bytes[index + 3] === 0xed &&
      bytes[index + 4]! >= 0xb0 &&
      bytes[index + 4]! <= 0xbf &&
      bytes[index + 5]! >= 0x80 &&
      bytes[index + 5]! <= 0xbf
    ) {
      const high = ((bytes[index]! & 0x0f) << 12) | ((bytes[index + 1]! & 0x3f) << 6) | (bytes[index + 2]! & 0x3f);
      const low = ((bytes[index + 3]! & 0x0f) << 12) | ((bytes[index + 4]! & 0x3f) << 6) | (bytes[index + 5]! & 0x3f);
      const code = 0x10000 + ((high - 0xd800) << 10) + (low - 0xdc00);
      out.push(
        0xf0 | (code >> 18),
        0x80 | ((code >> 12) & 0x3f),
        0x80 | ((code >> 6) & 0x3f),
        0x80 | (code & 0x3f),
      );
      index += 5;
      continue;
    }
    out.push(bytes[index]!);
  }
  return out;
}

export function escapeBytes(bytes: readonly number[]): string {
  return bytes
    .map((byte) => {
      if (byte === 0x22) return '\\22';
      if (byte === 0x5c) return '\\5C';
      if (byte >= 0x20 && byte < 0x7f) return String.fromCharCode(byte);
      return `\\${byte.toString(16).toUpperCase().padStart(2, "0")}`;
    })
    .join("");
}
