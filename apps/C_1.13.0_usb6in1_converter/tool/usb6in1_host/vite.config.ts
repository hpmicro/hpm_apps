import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

// Tauri v2 + Vite: fixed port, ignore src-tauri changes.
export default defineConfig({
  plugins: [react()],

  // Keep the Rust build log visible in the terminal.
  clearScreen: false,

  server: {
    host: "127.0.0.1", // Bind IPv4 explicitly (::1 binding may be restricted).
    port: 5173, // Avoid the Windows reserved port range (1335-1434 used by Hyper-V).
    strictPort: true,
    watch: {
      // Ignore the Rust project to avoid frontend hot-reloads.
      ignored: ["**/src-tauri/**"],
    },
  },

  // Production output consumed by src-tauri.
  build: {
    outDir: "dist",
    target: "es2021",
  },
});
