/**
 * Assignment lowering: compound/logical assignment and destructuring targets.
 */

import {
  SyntaxKind,
  AssignmentOperator,
  type ArrayLiteralExpression,
  type BinaryExpression,
  type ElementAccessExpression,
  type Expression,
  type Identifier,
  type ObjectLiteralExpression,
  type PropertyAccessExpression,
  type PropertyAssignment,
  type ShorthandPropertyAssignment,
  type SpreadElement,
} from "../../../ast/nodes.js";
import { SymbolKind } from "../../../binder/binder.js";
import { DiagnosticCode } from "../../../diagnostics/diagnostic.js";
import { i64, numberLiteral, XT_UNDEFINED } from "../../values.js";
import { NAMESPACE_PROPERTY_SETTERS } from "../lookup-tables.js";
import { BINARY_RUNTIME, compoundToBinary, propertyNameText } from "../tables.js";
import type { Generator } from "../generator.js";

export interface AssignmentExpressionMethods {
  emitAssignment(this: Generator, node: BinaryExpression): string;
  emitLogicalAssignment(this: Generator, node: BinaryExpression): string;
  emitAssignmentTarget(this: Generator, target: Expression, value: string): void;
  emitArrayAssignmentTarget(this: Generator, pattern: ArrayLiteralExpression, value: string): void;
  emitObjectAssignmentTarget(this: Generator, pattern: ObjectLiteralExpression, value: string): void;
}

/** True for `target = default` (only the plain assignment operator). */
function isPlainAssignment(node: Expression): boolean {
  if (node.kind !== SyntaxKind.BinaryExpression) return false;
  return ((node as BinaryExpression).operator as unknown as AssignmentOperator) === AssignmentOperator.Assign;
}

export const assignmentExpressionMethods: AssignmentExpressionMethods = {
  emitAssignment(node: BinaryExpression): string {
    const operator = node.operator as unknown as AssignmentOperator;
    const target = node.left;
    let value: string;
    if (operator === AssignmentOperator.Assign) {
      value = this.emitExpression(node.right);
    } else if (
      operator === AssignmentOperator.AmpersandAmpersandAssign ||
      operator === AssignmentOperator.BarBarAssign ||
      operator === AssignmentOperator.QuestionQuestionAssign
    ) {
      value = this.emitLogicalAssignment(node);
    } else {
      const current = this.emitExpression(target);
      const right = this.emitExpression(node.right);
      const binaryOperator = compoundToBinary(operator);
      const runtime = BINARY_RUNTIME[binaryOperator];
      if (!runtime) {
        this.unsupported(node, `assignment operator '${operator}'`);
        return i64(XT_UNDEFINED);
      }
      value = this.emitBinaryOperation(current, right, binaryOperator, runtime);
    }
    this.emitAssignmentTarget(target, value);
    return value;
  },

  emitLogicalAssignment(node: BinaryExpression): string {
    const operator = node.operator as unknown as AssignmentOperator;
    const target = node.left;
    const current = this.emitExpression(target);
    const result = this.alloca();
    this.emit(`  store i64 ${current}, i64* ${result}`);
    const rightLabel = this.label("assign.right");
    const endLabel = this.label("assign.end");
    let condition: string;
    if (operator === AssignmentOperator.AmpersandAmpersandAssign) {
      const truthy = this.reg();
      this.emit(`  ${truthy} = call i32 @xt_truthy(i64 ${current})`);
      condition = this.reg();
      this.emit(`  ${condition} = icmp ne i32 ${truthy}, 0`);
    } else if (operator === AssignmentOperator.BarBarAssign) {
      const truthy = this.reg();
      this.emit(`  ${truthy} = call i32 @xt_truthy(i64 ${current})`);
      const isTruthy = this.reg();
      this.emit(`  ${isTruthy} = icmp ne i32 ${truthy}, 0`);
      condition = this.reg();
      this.emit(`  ${condition} = xor i1 ${isTruthy}, true`);
    } else {
      const nullish = this.reg();
      this.emit(`  ${nullish} = call i64 @xt_is_nullish(i64 ${current})`);
      const truthy = this.reg();
      this.emit(`  ${truthy} = call i32 @xt_truthy(i64 ${nullish})`);
      condition = this.reg();
      this.emit(`  ${condition} = icmp ne i32 ${truthy}, 0`);
    }
    this.terminate(`br i1 ${condition}, label %${rightLabel}, label %${endLabel}`);
    this.startBlock(rightLabel);
    const right = this.emitExpression(node.right);
    this.emit(`  store i64 ${right}, i64* ${result}`);
    this.terminate(`br label %${endLabel}`);
    this.startBlock(endLabel);
    const value = this.reg();
    this.emit(`  ${value} = load i64, i64* ${result}`);
    this.emitAssignmentTarget(target, value);
    return value;
  },

  emitAssignmentTarget(target: Expression, value: string): void {
    switch (target.kind) {
      case SyntaxKind.Identifier: {
        const identifier = target as Identifier;
        const symbol = this.binding.symbolOfIdentifier.get(identifier);
        if (!symbol) return;
        if (symbol.kind === SymbolKind.Const || symbol.kind === SymbolKind.Import) {
          this.diagnostics.error(
            DiagnosticCode.CannotAssignToConst,
            symbol.kind === SymbolKind.Import
              ? `Cannot assign to '${symbol.name}' because it is an import.`
              : `Cannot assign to '${symbol.name}' because it is a constant.`,
            identifier,
            this.fileNameOf(identifier),
          );
          return;
        }
        this.writeSlot(symbol, value);
        return;
      }
      case SyntaxKind.PropertyAccessExpression: {
        const access = target as PropertyAccessExpression;
        /* `process.exitCode = 1`: a namespace property with a runtime setter.
         * Reads go through `NAMESPACE_PROPERTIES`, writes through the matching
         * entry here; a namespace without one keeps the generic object path. */
        const holder =
          access.expression.kind === SyntaxKind.Identifier ? (access.expression as Identifier) : undefined;
        const symbol = holder ? this.binding.symbolOfIdentifier.get(holder) : undefined;
        const namespace = holder ? (symbol ? this.namespaceOfSymbol(symbol) : holder.text) : undefined;
        const setter = namespace === undefined ? undefined : NAMESPACE_PROPERTY_SETTERS[namespace];
        if (setter) {
          const key = this.stringValue(access.name.text);
          this.extraDeclarations.add(`declare i64 @${setter}(i64, i64)`);
          this.emit(`  call i64 @${setter}(i64 ${key}, i64 ${value})`);
          return;
        }
        const object = this.emitExpression(access.expression);
        const key = this.stringValue(access.name.text);
        /* A store site gets the same four-entry inline cache a read site has:
         * `obj.x = v` in a hot loop otherwise resolves the property (own scan,
         * prototype-chain walk for setters) on every assignment. */
        this.extraDeclarations.add("declare i64 @xt_set_ic(i64, i64, i64, i64*)");
        const cache = `@st.${this.icCounter++}`;
        this.globals.push(`${cache} = internal global [8 x i64] zeroinitializer`);
        const slot = this.reg();
        this.emit(`  ${slot} = getelementptr [8 x i64], [8 x i64]* ${cache}, i64 0, i64 0`);
        this.emit(`  call i64 @xt_set_ic(i64 ${object}, i64 ${key}, i64 ${value}, i64* ${slot})`);
        return;
      }
      case SyntaxKind.ElementAccessExpression: {
        const access = target as ElementAccessExpression;
        const object = this.emitExpression(access.expression);
        const key = this.emitExpression(access.argumentExpression);
        this.emitElementWrite(object, key, value);
        return;
      }
      case SyntaxKind.ParenthesizedExpression:
      case SyntaxKind.NonNullExpression:
        this.emitAssignmentTarget((target as { expression: Expression }).expression, value);
        return;
      case SyntaxKind.ArrayLiteralExpression:
        this.emitArrayAssignmentTarget(target as ArrayLiteralExpression, value);
        return;
      case SyntaxKind.ObjectLiteralExpression:
        this.emitObjectAssignmentTarget(target as ObjectLiteralExpression, value);
        return;
      default:
        this.unsupported(target, "assignment target");
    }
  },

  /** `[a, b] = value` / `for ([a, b] of xs)`: assign each element of `value`. */
  emitArrayAssignmentTarget(pattern: ArrayLiteralExpression, value: string): void {
    /* Like a binding pattern, an assignment target reads through the iteration
     * protocol, so `[a, b] = new Set([1, 2])` works. */
    const iterator = this.reg();
    this.emit(`  ${iterator} = call i64 @xt_iter_open(i64 ${value})`);
    for (let index = 0; index < pattern.elements.length; index++) {
      const element = pattern.elements[index];
      const indexValue = numberLiteral(index);
      if (!element || element.kind === SyntaxKind.UndefinedKeyword) {
        /* elision hole: still consume one element */
        const ignored = this.reg();
        this.emit(`  ${ignored} = call i64 @xt_destructure_step(i64 ${iterator}, i64 ${indexValue})`);
        continue;
      }
      if (element.kind === SyntaxKind.SpreadElement) {
        const spread = element as SpreadElement;
        const rest = this.reg();
        this.emit(`  ${rest} = call i64 @xt_destructure_rest(i64 ${iterator}, i64 ${indexValue})`);
        this.emitAssignmentTarget(spread.expression, rest);
        continue;
      }
      let target: Expression = element;
      let fallback: Expression | undefined;
      if (isPlainAssignment(element)) {
        const binary = element as BinaryExpression;
        target = binary.left;
        fallback = binary.right;
      }
      let elementValue = this.reg();
      this.emit(`  ${elementValue} = call i64 @xt_destructure_step(i64 ${iterator}, i64 ${indexValue})`);
      if (fallback) elementValue = this.emitBindingDefault(elementValue, fallback);
      this.emitAssignmentTarget(target, elementValue);
    }
  },

  /** `{ a, b } = value` / `for ({ a } of xs)`: assign each property of `value`. */
  emitObjectAssignmentTarget(pattern: ObjectLiteralExpression, value: string): void {
    const excludedKeys: string[] = [];
    for (const property of pattern.properties) {
      if (property.kind === SyntaxKind.SpreadElement) {
        const rest = this.reg();
        const keys = this.emitValueArguments(excludedKeys);
        this.emit(`  ${rest} = call i64 @xt_object_rest(i64 ${value}, i32 ${keys.argc}, i64* ${keys.ptr})`);
        this.emitAssignmentTarget((property as SpreadElement).expression, rest);
        continue;
      }
      if (property.kind === SyntaxKind.PropertyAssignment) {
        const assignment = property as PropertyAssignment;
        let key: string;
        if (assignment.name.kind === SyntaxKind.ComputedPropertyName) {
          key = this.emitExpression((assignment.name as { expression: Expression }).expression);
        } else {
          key = this.stringValue(propertyNameText(assignment.name));
        }
        excludedKeys.push(key);
        let target: Expression = assignment.initializer;
        let fallback: Expression | undefined;
        if (isPlainAssignment(target)) {
          const binary = target as BinaryExpression;
          target = binary.left;
          fallback = binary.right;
        }
        let elementValue = this.reg();
        this.emit(`  ${elementValue} = call i64 @xt_get(i64 ${value}, i64 ${key})`);
        if (fallback) elementValue = this.emitBindingDefault(elementValue, fallback);
        this.emitAssignmentTarget(target, elementValue);
        continue;
      }
      const shorthand = property as ShorthandPropertyAssignment;
      /* A destructuring target reads the source key, not the (possibly
       * bundler-renamed) binding name. */
      const key = this.stringValue(shorthand.propertyName);
      excludedKeys.push(key);
      let elementValue = this.reg();
      this.emit(`  ${elementValue} = call i64 @xt_get(i64 ${value}, i64 ${key})`);
      if (shorthand.initializer) elementValue = this.emitBindingDefault(elementValue, shorthand.initializer);
      this.emitAssignmentTarget(shorthand.name, elementValue);
    }
  },
};

