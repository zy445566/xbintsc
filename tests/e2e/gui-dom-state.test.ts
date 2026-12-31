/**
 * End-to-end audit of DOM attribute/property writes and live element state.
 *
 * Reflecting an attribute (class, id, style, data-*, ...) is presentation-only
 * and must never re-initialise a node or drop what the user entered. The only
 * attributes that may change live form state are `value`/`checked`/`selected`
 * (through the browser's dirty-flag rules) and the canvas `width`/`height`
 * pair (which clears the bitmap, like a browser).
 */

import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { createGuiHarness, guiAvailable } from "./gui-helpers.js";

const harness = createGuiHarness();

describe.skipIf(!guiAvailable)("gui extension — DOM state survives attribute writes", () => {
  beforeAll(() => harness.setup());
  afterAll(() => harness.cleanup());

  it("keeps live form state across ordinary attributes on every control", () => {
    const { value } = harness.compileAndRun(
      "dom-attrs-keep-form-state",
      `
      import { createWindow, run } from "gui";

      const HTML = \`
      <html><body style="margin:0">
        <div id="box">
          <input id="text" type="text" value="seed">
          <input id="pass" type="password" value="pw">
          <input id="check" type="checkbox">
          <input id="range" type="range" min="0" max="10" value="4">
          <textarea id="note">seed</textarea>
          <select id="sel"><option value="a">A</option><option value="b">B</option></select>
        </div>
      </body></html>\`;

      const win = createWindow({ headless: true, width: 360, height: 260 });
      win.on("ready", () => {
        const doc: any = win.document;
        win.loadHTML(HTML);
        const text: any = doc.getElementById("text");
        const pass: any = doc.getElementById("pass");
        const check: any = doc.getElementById("check");
        const range: any = doc.getElementById("range");
        const note: any = doc.getElementById("note");
        const sel: any = doc.getElementById("sel");

        text.focus();
        win.sendEvent("keydown", { key: "X" });
        pass.focus();
        win.sendEvent("keydown", { key: "Y" });
        check.click();
        range.value = "9";
        note.focus();
        win.sendEvent("keydown", { key: "Z" });
        note.setSelectionRange(1, 2);
        sel.selectedIndex = 1;

        const controls: any[] = [text, pass, check, range, note, sel];
        const snapshot = () => [
          text.value, pass.value, check.checked, check.value, range.value,
          note.value, note.selectionStart, note.selectionEnd, sel.value, sel.selectedIndex,
        ].join("|");
        const before = snapshot();

        const attrs: string[] = ["class", "id", "style", "title", "lang", "dir",
          "data-test", "aria-label", "name", "placeholder", "min", "max", "step",
          "maxlength", "tabindex", "autocomplete", "spellcheck"];
        for (const attr of attrs) {
          for (const el of controls) {
            el.setAttribute(attr, attr === "id" ? el.id : "v");
          }
        }

        // Property reflections and classList/style/dataset helpers.
        text.className = "a b";
        text.classList.add("c");
        text.classList.toggle("d");
        text.style.color = "red";
        text.style.width = "80px";
        text.dataset.role = "input";
        text.id = "text2";
        text.name = "renamed";
        text.placeholder = "p2";
        text.maxLength = 12;
        text.tabIndex = 2;
        text.hidden = false;
        text.disabled = false;

        // Ancestor mutations force a restyle of the whole subtree.
        const box: any = doc.getElementById("box");
        box.className = "container hot";
        box.style.padding = "4px";
        box.setAttribute("data-state", "busy");
        box.id = "box";

        for (const attr of ["class", "title", "data-test", "aria-label"]) {
          for (const el of controls) el.removeAttribute(attr);
        }

        console.log("same=" + (before === snapshot()));
        console.log("state=" + snapshot());
        win.close();
      });
      win.loadHTML(HTML);
      run();
      `,
    );

    expect(value("same")).toBe("true");
    expect(value("state")).toBe("seedX|pwY|true|on|9|seedZ|1|2|b|1");
  });

  it("follows value/checked/selected attribute changes only until the user dirties them", () => {
    const { value } = harness.compileAndRun(
      "dom-attribute-dirty-flags",
      `
      import { createWindow, run } from "gui";

      const HTML = \`
      <html><body style="margin:0">
        <form id="f">
          <input id="plain" value="a">
          <input id="typed" value="a">
          <input id="cb" type="checkbox">
          <textarea id="ta">old</textarea>
          <textarea id="ta2">old</textarea>
          <select id="sel"><option value="a">A</option><option value="b">B</option></select>
          <input id="r1" type="radio" name="g" value="1" checked>
          <input id="r2" type="radio" name="g" value="2">
        </form>
      </body></html>\`;

      const win = createWindow({ headless: true, width: 360, height: 260 });
      win.on("ready", () => {
        const doc: any = win.document;
        win.loadHTML(HTML);
        const form: any = doc.getElementById("f");
        const plain: any = doc.getElementById("plain");
        const typed: any = doc.getElementById("typed");
        const cb: any = doc.getElementById("cb");
        const ta: any = doc.getElementById("ta");
        const ta2: any = doc.getElementById("ta2");
        const sel: any = doc.getElementById("sel");
        const r1: any = doc.getElementById("r1");
        const r2: any = doc.getElementById("r2");

        // Pristine value follows the attribute (browser's default value).
        plain.setAttribute("value", "b");
        console.log("plain-set=" + plain.value);
        plain.removeAttribute("value");
        console.log("plain-removed=" + plain.value);
        plain.setAttribute("value", "c");
        console.log("plain-again=" + plain.value);

        // Once the script/user sets the live value it is dirty.
        plain.value = "set";
        plain.setAttribute("value", "d");
        console.log("plain-dirty=" + plain.value);

        typed.focus();
        win.sendEvent("keydown", { key: "X" });
        typed.setAttribute("value", "z");
        console.log("typed=" + typed.value);

        cb.setAttribute("checked", "");
        console.log("cb-attr-on=" + cb.checked);
        cb.removeAttribute("checked");
        console.log("cb-attr-off=" + cb.checked);
        cb.click();
        cb.click();
        console.log("cb-clicked=" + cb.checked);
        cb.setAttribute("checked", "");
        console.log("cb-dirty=" + cb.checked);
        cb.removeAttribute("checked");

        // A pristine textarea tracks its text content; a dirty one does not.
        ta.textContent = "new";
        console.log("ta-text=" + ta.value);
        ta2.focus();
        win.sendEvent("keydown", { key: "X" });
        ta2.textContent = "changed";
        console.log("ta2-dirty=" + ta2.value);

        // An option's selected attribute drives its select live, as in browsers.
        const optB: any = sel.querySelector("option[value='b']");
        optB.setAttribute("selected", "");
        console.log("sel-attr=" + sel.value + ":" + sel.selectedIndex);
        sel.selectedIndex = 0;
        console.log("sel-live=" + sel.value + ":" + sel.selectedIndex);
        optB.removeAttribute("selected");
        console.log("sel-removed=" + sel.value + ":" + sel.selectedIndex);
        optB.setAttribute("selected", "");

        // Radio checked attributes select the member; the live choice survives.
        r2.click();
        console.log("radio-click=" + r1.checked + ":" + r2.checked);
        r1.setAttribute("checked", "");
        console.log("radio-attr=" + r1.checked + ":" + r2.checked);

        // A form reset restores attributes/text content and clears the dirty flags.
        form.reset();
        console.log("reset=" + [plain.value, typed.value, cb.checked, ta.value, ta2.value,
                                 sel.value + ":" + sel.selectedIndex].join("|"));
        win.close();
      });
      win.loadHTML(HTML);
      run();
      `,
    );

    expect(value("plain-set")).toBe("b");
    expect(value("plain-removed")).toBe("");
    expect(value("plain-again")).toBe("c");
    expect(value("plain-dirty")).toBe("set");
    expect(value("typed")).toBe("aX");
    expect(value("cb-attr-on")).toBe("true");
    expect(value("cb-attr-off")).toBe("false");
    expect(value("cb-clicked")).toBe("false");
    expect(value("cb-dirty")).toBe("false");
    expect(value("ta-text")).toBe("new");
    expect(value("ta2-dirty")).toBe("oldX");
    expect(value("sel-attr")).toBe("b:1");
    expect(value("sel-live")).toBe("a:0");
    expect(value("sel-removed")).toBe("a:0");
    expect(value("radio-click")).toBe("false:true");
    expect(value("radio-attr")).toBe("true:false");
    expect(value("reset")).toBe("d|z|false|new|changed|b:1");
  });

  it("keeps canvas pixels, listeners, context and node identity on attribute writes", () => {
    const { value } = harness.compileAndRun(
      "dom-non-form-state",
      `
      import { createWindow, run } from "gui";

      const HTML = \`
      <html><body style="margin:0">
        <div id="box"><canvas id="cv" width="20" height="20"></canvas><span id="label">x</span></div>
      </body></html>\`;

      const win = createWindow({ headless: true, width: 200, height: 120 });
      win.on("ready", () => {
        const doc: any = win.document;
        win.loadHTML(HTML);
        const box: any = doc.getElementById("box");
        const cv: any = doc.getElementById("cv");
        const ctx: any = cv.getContext("2d");
        ctx.fillStyle = "#ff0000";
        ctx.fillRect(0, 0, 4, 4);
        const before = ctx.getImageData(1, 1, 1, 1).data.join(",");
        let clicks = 0;
        cv.addEventListener("click", () => { clicks++; });

        for (const name of ["class", "id", "style", "title", "data-x", "aria-label"]) {
          cv.setAttribute(name, name === "id" ? cv.id : "v");
          box.setAttribute(name, name === "id" ? box.id : "v");
        }
        cv.className = "paint";
        cv.style.opacity = "0.5";
        cv.dataset.role = "chart";
        box.style.color = "blue";

        const after = ctx.getImageData(1, 1, 1, 1).data.join(",");
        cv.click();
        console.log("pixels=" + before + ":" + (before === after));
        console.log("listener=" + clicks);
        console.log("identity=" + (doc.getElementById("cv") === cv) + ":" +
                    (cv.getContext("2d") === ctx) + ":" + doc.getElementById("label").textContent);

        // Setting width clears the bitmap, exactly like a browser canvas.
        cv.width = 40;
        console.log("resize=" + ctx.getImageData(1, 1, 1, 1).data.join(","));
        win.close();
      });
      win.loadHTML(HTML);
      run();
      `,
    );

    expect(value("pixels")).toBe("255,0,0,255:true");
    expect(value("listener")).toBe("1");
    expect(value("identity")).toBe("true:true:x");
    expect(value("resize")).toBe("0,0,0,0");
  });
});
