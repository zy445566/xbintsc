/**
 * End-to-end tests for reading pixels back from a window without showing it.
 */

import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { createGuiHarness, guiAvailable } from "./gui-helpers.js";

const harness = createGuiHarness();

describe.skipIf(!guiAvailable)("gui extension — window capture", () => {
  beforeAll(() => harness.setup());
  afterAll(() => harness.cleanup());

  it("captures a hidden window's current background and returns independent buffers", () => {
    const { stdout } = harness.compileAndRun(
      "hidden-capture",
      `
      import { createWindow } from "gui";

      let ready = false;
      const win = createWindow({ title: "hidden", width: 64, height: 48, hidden: true, highDensity: false });
      win.on("ready", () => { ready = true; });
      win.setBackground("#ff0000");
      win.loadHTML("<body></body>");
      const first = await win.capturePixels();
      const firstBytes = new Uint8Array(first.data);
      console.log("size=" + first.width + "x" + first.height);
      console.log("first=" + firstBytes[0] + "," + firstBytes[1] + "," + firstBytes[2] + "," + firstBytes[3]);
      console.log("format=" + first.format);
      console.log("ready=" + ready);

      const second = await win.capturePixels();
      const secondBytes = new Uint8Array(second.data);
      console.log("distinct=" + (first.data !== second.data));
      firstBytes[0] = 7;
      console.log("second=" + secondBytes[0] + "," + secondBytes[1] + "," + secondBytes[2] + "," + secondBytes[3]);

      win.setBackground("#0000ff");
      const changed = await win.capturePixels();
      const changedBytes = new Uint8Array(changed.data);
      console.log("changed=" + changedBytes[0] + "," + changedBytes[1] + "," + changedBytes[2] + "," + changedBytes[3]);

      const png = await win.capture();
      const pngBytes = new Uint8Array(png);
      console.log("png=" + pngBytes[0] + "," + pngBytes[1] + "," + pngBytes[2] + "," + pngBytes[3] + "," + pngBytes[4]);
      win.close();
      `,
      { autocloseMs: 15_000 },
    );
    expect(stdout).toContain("first=255,0,0,255");
    expect(stdout).toContain("format=rgba8");
    expect(stdout).toContain("ready=true");
    expect(stdout).toContain("distinct=true");
    expect(stdout).toContain("second=255,0,0,255");
    expect(stdout).toContain("changed=0,0,255,255");
    expect(stdout).toContain("png=137,80,78,71,13");
  });

  it("pulls raw frames from a live stream with backpressure and cancellation", () => {
    const { stdout } = harness.compileAndRun(
      "capture-stream",
      `
      import { createWindow } from "gui";

      const win = createWindow({ title: "stream", width: 32, height: 24, hidden: true, highDensity: false });
      win.setBackground("#00ff00");
      win.loadHTML("<body></body>");
      const reader = win.captureFrames({ fps: 30 }).getReader();
      const first = await reader.read();
      const second = await reader.read();
      const a = first.value;
      const b = second.value;
      const bytes = new Uint8Array(a.data);
      console.log("done=" + first.done + "," + second.done);
      console.log("frame=" + a.width + "x" + a.height + ":" + a.format);
      console.log("pixel=" + bytes[0] + "," + bytes[1] + "," + bytes[2] + "," + bytes[3]);
      console.log("sequence=" + a.sequence + "," + b.sequence);
      console.log("ordered=" + (b.timestamp > a.timestamp));
      await reader.cancel();
      console.log("open=" + win.isOpen());
      win.close();
      `,
      { autocloseMs: 15_000 },
    );
    expect(stdout).toContain("done=false,false");
    expect(stdout).toMatch(/frame=\d+x\d+:rgba8/);
    expect(stdout).toContain("pixel=0,255,0,255");
    expect(stdout).toContain("sequence=1,2");
    expect(stdout).toContain("ordered=true");
    expect(stdout).toContain("open=true");
  });

  it("captures rendered DOM pixels top-down without the window being shown", () => {
    const { stdout } = harness.compileAndRun(
      "capture-orientation",
      `
      import { createWindow } from "gui";

      const win = createWindow({ title: "orientation", width: 40, height: 24, hidden: true, highDensity: false });
      win.setBackground("#ff0000");
      win.loadHTML("<style>html,body{margin:0;padding:0}</style><div style='height:6px;background:#0000ff'></div>");
      const shot = await win.capturePixels();
      const bytes = new Uint8Array(shot.data);
      const bottom = (shot.height - 1) * shot.width * 4;
      console.log("bytes=" + shot.data.byteLength + ":" + shot.width + "x" + shot.height);
      console.log("top=" + bytes[0] + "," + bytes[1] + "," + bytes[2] + "," + bytes[3]);
      console.log("bottom=" + bytes[bottom] + "," + bytes[bottom + 1] + "," + bytes[bottom + 2] + "," + bytes[bottom + 3]);
      win.close();
      `,
      { autocloseMs: 15_000 },
    );
    expect(stdout).toMatch(/bytes=\d+:\d+x\d+/);
    expect(stdout).toContain("top=0,0,255,255");
    expect(stdout).toContain("bottom=255,0,0,255");
  });
});
