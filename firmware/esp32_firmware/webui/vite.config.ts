import path from 'path';
import { defineConfig, loadEnv, type Plugin } from 'vite';
import react from '@vitejs/plugin-react';

/**
 * Vite's HTML plugin always emits `<script type="module" crossorigin>`.
 * The ESP32 SPIFFS checker rejects that tag, and a classic IIFE bundle must
 * load as a classic script. `type="module"` already defers execution until
 * the document is parsed, so the replacement keeps `defer`. Without it the
 * script in `<head>` would run before `#root` exists.
 *
 * Rewrite idea: Vite discussion #11926 (chenxch) and the Stack Overflow
 * answer by rakeen, which strip `type="module"` / `crossorigin`. This plugin
 * also drops `rel="modulepreload"` links, which only apply to ES modules.
 */
function classicScriptHtml(): Plugin {
  return {
    name: 'classic-script-html',
    apply: 'build',
    transformIndexHtml: {
      order: 'post',
      handler(html) {
        const withoutPreload = html.replace(
          /<link\b[^>]*\brel\s*=\s*["']modulepreload["'][^>]*>\s*/gi,
          '',
        );
        return withoutPreload.replace(/<script\b([^>]*)>/gi, (full, attrs: string) => {
          if (!/\btype\s*=\s*["']module["']/i.test(attrs)) {
            return full;
          }
          let next = attrs
            .replace(/\s*\btype\s*=\s*["']module["']/gi, '')
            .replace(/\s*\bcrossorigin(?:\s*=\s*(["']).*?\1)?/gi, '');
          if (!/\bdefer\b/i.test(next) && !/\basync\b/i.test(next)) {
            next += ' defer';
          }
          return `<script${next}>`;
        });
      },
    },
  };
}

export default defineConfig(({ mode }) => {
  const env = loadEnv(mode, '.', '');
  const proxyTarget = env.VITE_API_PROXY_TARGET || 'http://192.168.4.1';
  const apiProxy = {
    '/api': {
      target: proxyTarget,
      changeOrigin: true,
    },
  };
  return {
    // Relative asset URLs work from SPIFFS at http://192.168.4.1/ and from
    // the Capacitor WebView, whose origin is http://localhost.
    base: mode === 'production' ? './' : '/',
    server: {
      port: 3000,
      host: '0.0.0.0',
      // Proxy ESP32 API calls during local development
      proxy: apiProxy,
    },
    preview: {
      proxy: apiProxy,
    },
    build: {
      outDir: 'dist',
      // SPIFFS serves one classic script. Capacitor web plugins use
      // dynamic import(); IIFE cannot split, so those chunks are inlined.
      cssCodeSplit: false,
      modulePreload: false,
      rollupOptions: {
        output: {
          format: 'iife',
          inlineDynamicImports: true,
          manualChunks: undefined,
          entryFileNames: 'assets/[name]-[hash].js',
          assetFileNames: 'assets/[name]-[hash][extname]',
        },
      },
    },
    plugins: [react(), classicScriptHtml()],
    resolve: {
      alias: {
        '@': path.resolve(__dirname, '.'),
      },
    },
  };
});
