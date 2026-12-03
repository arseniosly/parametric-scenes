import { defineConfig } from "vite";
// GitHub Pages serves the site from /<repo>/
export default defineConfig({
  base: "/parametric-scenes/",
  build: { outDir: "dist", target: "es2022" },
});
