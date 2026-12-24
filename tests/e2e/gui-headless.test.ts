/**
 * End-to-end tests for pages created with `createWindow({ headless: true })`.
 */

import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { createGuiHarness, guiAvailable } from "./gui-helpers.js";

const harness = createGuiHarness();

/** Making the configured display driver unusable forces the headless page to
 * fall back to SDL's windowless offscreen/dummy driver instead of needing a
 * desktop session. */
const NO_VIDEO_DRIVER = { SDL_VIDEODRIVER: "xbintsc-must-not-init-video" };

describe.skipIf(!guiAvailable)("gui extension — headless pages", () => {
  beforeAll(() => harness.setup());
  afterAll(() => harness.cleanup());

  it("renders, resizes and captures without initializing a native window", () => {
    const { stdout } = harness.compileAndRun(
      "headless-page",
      `
      import { createWindow } from "gui";

      const win = createWindow({ headless: true, width: 48, height: 32, pixelRatio: 2 });
      let ready = false;
      win.on("ready", () => { ready = true; });
      win.setBackground("#112233");
      win.loadHTML("<style>html,body{margin:0;padding:0}</style><div style='height:4px;background:#00ff00'></div>");

      const shot = await win.capturePixels();
      const bytes = new Uint8Array(shot.data);
      const bottom = (shot.height - 1) * shot.width * 4;
      console.log("size=" + shot.width + "x" + shot.height);
      console.log("format=" + shot.format);
      console.log("scale=" + win.devicePixelRatio);
      console.log("top=" + bytes[0] + "," + bytes[1] + "," + bytes[2] + "," + bytes[3]);
      console.log("bottom=" + bytes[bottom] + "," + bytes[bottom + 1] + "," + bytes[bottom + 2] + "," + bytes[bottom + 3]);
      console.log("ready=" + ready);

      win.setSize(24, 16);
      const resized = await win.capturePixels();
      console.log("resized=" + resized.width + "x" + resized.height);
      console.log("open=" + win.isOpen());
      win.close();
      `,
      { autocloseMs: 15_000, env: NO_VIDEO_DRIVER },
    );
    expect(stdout).toContain("size=96x64");
    expect(stdout).toContain("format=rgba8");
    expect(stdout).toContain("scale=2");
    expect(stdout).toContain("top=0,255,0,255");
    expect(stdout).toContain("bottom=17,34,51,255");
    expect(stdout).toContain("ready=true");
    expect(stdout).toContain("resized=48x32");
    expect(stdout).toContain("open=true");
  });

  it("rejects window-only options and invalid pixel ratios before creating anything", () => {
    const { stdout } = harness.compileAndRun(
      "headless-options",
      `
      import { createWindow } from "gui";

      let hidden = false;
      let borderless = false;
      let ratio = false;
      let windowRatio = false;
      try { createWindow({ headless: true, hidden: true }); } catch (error) { hidden = true; }
      try { createWindow({ headless: true, borderless: true }); } catch (error) { borderless = true; }
      try { createWindow({ headless: true, pixelRatio: 0 }); } catch (error) { ratio = true; }
      try { createWindow({ pixelRatio: 2 }); } catch (error) { windowRatio = true; }
      console.log("rejected=" + hidden + "," + borderless + "," + ratio + "," + windowRatio);
      `,
      { autocloseMs: 15_000, env: NO_VIDEO_DRIVER },
    );
    expect(stdout).toContain("rejected=true,true,true,true");
  });

  it("runs requestAnimationFrame and capture through run() without a native window", () => {
    const { stdout } = harness.compileAndRun(
      "headless-run",
      `
      import { createWindow, run } from "gui";

      const win = createWindow({ headless: true, width: 32, height: 32 });
      win.setBackground("#ff0000");
      win.loadHTML("<body></body>");
      win.on("ready", () => {
        win.requestAnimationFrame((timestamp) => {
          console.log("animated=" + (timestamp > 0));
          win.capturePixels().then((shot) => {
            console.log("run-pixels=" + shot.width + "x" + shot.height);
            win.close();
          });
        });
      });
      run();
      console.log("exited");
      `,
      { autocloseMs: 15_000, env: NO_VIDEO_DRIVER },
    );
    expect(stdout).toContain("animated=true");
    expect(stdout).toContain("run-pixels=32x32");
    expect(stdout).toContain("exited");
  });
});
