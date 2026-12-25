import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

export default defineConfig({
  plugins: [react()],

  // The plugin serves these files from memory, not from a web server root.
  base: "./",

  server: {
    port: 5173,
    strictPort: true,
  },

  build: {
    outDir: "dist",
    emptyOutDir: true,
    target: "es2022",
    // The bundle is embedded in the binary and served from memory, so its size costs
    // no download and splitting it would buy nothing. Raised past the default 500 kB
    // so the warning stays useful as a "something grew unexpectedly" signal.
    chunkSizeWarningLimit: 1200,
    // Stable file names keep the embedded bundle diff-friendly.
    rollupOptions: {
      output: {
        entryFileNames: "assets/[name].js",
        chunkFileNames: "assets/[name].js",
        assetFileNames: "assets/[name].[ext]",
      },
      onwarn (warning, defaultHandler) {
        // JUCE's native-interop check evals the scripts an Android web view injects.
        // It is their file, we do not build for Android, and there is nothing to fix
        // on our side of the submodule.
        const from = warning.id ?? warning.loc?.file ?? "";

        if (warning.code === "EVAL" && from.includes("check_native_interop"))
          return;

        defaultHandler(warning);
      },
    },
  },
});
