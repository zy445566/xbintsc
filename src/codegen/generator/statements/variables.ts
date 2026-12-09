/**
 * Variable lowering: declarations, destructuring bindings, default values and
 * enum objects.
 */

import {
  SyntaxKind,
  type ArrayBindingPattern,
  type BindingName,
  type EnumDeclaration,
  type Expression,
  type ObjectBindingPattern,
  type VariableStatement,
} from "../../../ast/nodes.js";
import { i64, numberLiteral, XT_UNDEFINED } from "../../values.js";
import { propertyNameText } from "../tables.js";
import type { Generator } from "../generator.js";

export interface VariableStatementMethods {
  emitVariableStatement(this: Generator, statement: VariableStatement): void;
  emitBindingPattern(this: Generator, name: BindingName, value: string): void;
  emitBindingDefault(this: Generator, value: string, initializer: Expression): string;
  emitEnum(this: Generator, statement: EnumDeclaration): void;
}

export const variableStatementMethods: VariableStatementMethods = {
  emitVariableStatement(statement: VariableStatement): void {
    for (const declaration of statement.declarationList.declarations) {
      if (declaration.name.kind === SyntaxKind.Identifier) {
        const symbol = this.binding.symbolOfDeclaration.get(declaration);
        if (!symbol) {
          if (declaration.initializer) this.emitExpression(declaration.initializer);
          continue;
        }
        if (this.current.slots.has(symbol.id)) {
          // Hoisted `var`, or a box created early for a captured binding
          // declared textually after a hoisted function: do not redeclare the
          // slot, but assigning an initializer is still part of the statement.
          if (declaration.initializer) {
            this.writeSlot(symbol, this.emitExpression(declaration.initializer));
          }
          continue;
        }
        if (symbol.boxed) {
          // A captured binding lives in a box. Create the box *before*
          // evaluating the initializer so a self-referencing closure
          // (`const f = () => f()`) captures the box, not a copy of the
          // still-uninitialised value.
          this.declareSlot(symbol, i64(XT_UNDEFINED));
          if (declaration.initializer) this.writeSlot(symbol, this.emitExpression(declaration.initializer));
          continue;
        }
        const initial = declaration.initializer ? this.emitExpression(declaration.initializer) : i64(XT_UNDEFINED);
        this.declareSlot(symbol, initial);
      } else {
        const initial = declaration.initializer ? this.emitExpression(declaration.initializer) : i64(XT_UNDEFINED);
        this.emitBindingPattern(declaration.name, initial);
      }
    }
  },

  /** Lower a destructuring binding pattern, declaring each bound identifier. */
  emitBindingPattern(name: BindingName, value: string): void {
    if (name.kind === SyntaxKind.Identifier) {
      const symbol = this.binding.symbolOfDeclaration.get(name);
      if (!symbol) return;
      if (this.current.slots.has(symbol.id)) this.writeSlot(symbol, value);
      else this.declareSlot(symbol, value);
      return;
    }
    if (name.kind === SyntaxKind.ArrayBindingPattern) {
      const pattern = name as ArrayBindingPattern;
      /* Array destructuring is defined over the iteration protocol, not index
       * access: `const [a] = new Set([1])` and `const [k, v] = map` must work.
       * Open the iterator once (no allocation for an array/string target) and
       * consume one element per pattern position. */
      const iterator = this.reg();
      this.emit(`  ${iterator} = call i64 @xt_iter_open(i64 ${value})`);
      for (let index = 0; index < pattern.elements.length; index++) {
        const element = pattern.elements[index];
        const indexValue = numberLiteral(index);
        if (!element) {
          /* An elision still advances a generator / custom iterator. */
          const ignored = this.reg();
          this.emit(`  ${ignored} = call i64 @xt_destructure_step(i64 ${iterator}, i64 ${indexValue})`);
          continue;
        }
        let elementValue: string;
        if (element.dotDotDotToken) {
          elementValue = this.reg();
          this.emit(`  ${elementValue} = call i64 @xt_destructure_rest(i64 ${iterator}, i64 ${indexValue})`);
        } else {
          elementValue = this.reg();
          this.emit(`  ${elementValue} = call i64 @xt_destructure_step(i64 ${iterator}, i64 ${indexValue})`);
        }
        if (element.initializer) elementValue = this.emitBindingDefault(elementValue, element.initializer);
        this.emitBindingPattern(element.name, elementValue);
      }
      return;
    }
    const pattern = name as ObjectBindingPattern;
    /* Keys named by the pattern are excluded from `...rest`. */
    const excludedKeys: string[] = [];
    for (const element of pattern.elements) {
      if (element.dotDotDotToken) {
        const rest = this.reg();
        const keys = this.emitValueArguments(excludedKeys);
        this.emit(`  ${rest} = call i64 @xt_object_rest(i64 ${value}, i32 ${keys.argc}, i64* ${keys.ptr})`);
        this.emitBindingPattern(element.name, rest);
        continue;
      }
      const key = element.propertyName ?? (element.name.kind === SyntaxKind.Identifier ? element.name : undefined);
      const keyValue = this.stringValue(key ? propertyNameText(key) : "undefined");
      excludedKeys.push(keyValue);
      let elementValue = this.reg();
      this.emit(`  ${elementValue} = call i64 @xt_get(i64 ${value}, i64 ${keyValue})`);
      if (element.initializer) elementValue = this.emitBindingDefault(elementValue, element.initializer);
      this.emitBindingPattern(element.name, elementValue);
    }
  },

  /**
   * `x = fallback` in a binding pattern: only apply when `x` is `undefined`.
   *
   * The initializer is emitted inside its own block, so it is evaluated *only*
   * when the property is missing — the specification's order. A `select` cannot
   * do that: it would evaluate the fallback unconditionally, which runs side
   * effects and throws for defaults like `canvas = createCanvasElement()` that
   * assume they are only reached when the caller passed nothing.
   */
  emitBindingDefault(value: string, initializer: Expression): string {
    const slot = this.alloca();
    this.emit(`  store i64 ${value}, i64* ${slot}`);
    const isUndefined = this.reg();
    this.emit(`  ${isUndefined} = call i64 @xt_seq(i64 ${value}, i64 ${i64(XT_UNDEFINED)})`);
    const truthy = this.reg();
    this.emit(`  ${truthy} = call i32 @xt_truthy(i64 ${isUndefined})`);
    const condition = this.reg();
    this.emit(`  ${condition} = icmp ne i32 ${truthy}, 0`);
    const defaultLabel = this.label("bind.default");
    const endLabel = this.label("bind.end");
    this.terminate(`br i1 ${condition}, label %${defaultLabel}, label %${endLabel}`);
    this.startBlock(defaultLabel);
    const fallback = this.emitExpression(initializer);
    this.emit(`  store i64 ${fallback}, i64* ${slot}`);
    this.terminate(`br label %${endLabel}`);
    this.startBlock(endLabel);
    const result = this.reg();
    this.emit(`  ${result} = load i64, i64* ${slot}`);
    return result;
  },

  /**
   * `enum E { A, B }` (and `const enum`) lowers to a runtime object with both
   * forward (`E.A`) and reverse (`E[0] === "A"`) numeric mappings.
   */
  emitEnum(statement: EnumDeclaration): void {
    const symbol = this.binding.symbolOfDeclaration.get(statement);
    const object = this.reg();
    this.emit(`  ${object} = call i64 @xt_object_new()`);
    let next = 0;
    for (const member of statement.members) {
      const name = propertyNameText(member.name);
      const key = this.stringValue(name);
      let value: string;
      if (member.initializer) {
        value = this.emitExpression(member.initializer);
        if (member.initializer.kind === SyntaxKind.NumericLiteral) {
          const numeric = (member.initializer as { value?: number }).value ?? 0;
          next = numeric + 1;
        } else {
          next++; 
        }
      } else {
        value = numberLiteral(next);
        next++;
      }
      this.emit(`  call i64 @xt_set(i64 ${object}, i64 ${key}, i64 ${value})`);
      // Reverse mapping (only meaningful for numeric members).
      if (!member.initializer || member.initializer.kind === SyntaxKind.NumericLiteral) {
        const reverseKey = this.stringValue(name);
        this.emit(`  call i64 @xt_set(i64 ${object}, i64 ${value}, i64 ${reverseKey})`);
      }
    }
    if (symbol) this.declareSlot(symbol, object);
  },
};
