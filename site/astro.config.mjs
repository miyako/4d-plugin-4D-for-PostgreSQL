// Feature site for 4D for PostgreSQL: Astro + Starlight, static output for GitHub Pages.
// scripts/sync-content.mjs runs first (npm run build / dev) and writes src/generated/site.json,
// which says which repository documents exist; the sidebar shows only what is there.
import fs from 'node:fs';
import { defineConfig } from 'astro/config';
import starlight from '@astrojs/starlight';

const data = JSON.parse(fs.readFileSync(new URL('./src/generated/site.json', import.meta.url), 'utf8'));
const has = data.available;
const grammar = JSON.parse(fs.readFileSync(new URL('./src/grammars/4d.json', import.meta.url), 'utf8'));

// GitHub Pages serves a project site under /<repository>/. The Pages workflow passes the
// values actions/configure-pages reports; these defaults match them.
const site = process.env.SITE_ORIGIN || 'https://miyako.github.io';
const base = process.env.SITE_BASE || '/4d-plugin-4D-for-PostgreSQL';

// The repository documents, synced into docs/ by sync-content.mjs. Every source exists today;
// a missing one would simply be absent, so each entry is unconditional but ordered.
const repoDocs = [
  { label: 'Compatibility', slug: 'docs/compatibility' },
  { label: 'Migration guide', slug: 'docs/migration' },
  { label: 'Security', slug: 'docs/security' },
  { label: 'Building', slug: 'docs/building' },
  { label: 'Testing', slug: 'docs/testing' },
  { label: 'Changelog', slug: 'docs/changelog' },
].filter((d) => has[d.key]);

export default defineConfig({
  site,
  base,
  trailingSlash: 'always',
  integrations: [
    starlight({
      title: '4D for PostgreSQL',
      description:
        'PostgreSQL for 4D: a clean-room replacement for the 2004 4D for PostgreSQL plug-in. All 48 PGSQL_* commands on a statically linked libpq 18 with OpenSSL and full Unicode, for macOS and Windows.',
      logo: { src: './src/assets/logo.svg', alt: '' },
      favicon: '/favicon.svg',
      social: [{ icon: 'github', label: 'GitHub', href: data.github }],
      editLink: { baseUrl: `${data.github}/edit/main/site/` },
      lastUpdated: false,
      customCss: ['./src/styles/theme.css'],
      components: { Footer: './src/components/Footer.astro', Hero: './src/components/Hero.astro' },
      expressiveCode: {
        shiki: { langs: [grammar] },
        themes: ['github-dark-default', 'github-light-default'],
        styleOverrides: { borderRadius: '0.6rem', codeFontSize: '0.85rem' },
        defaultProps: { wrap: true },
      },
      head: [
        { tag: 'meta', attrs: { property: 'og:image', content: `${site}${base}/og.jpg` } },
        { tag: 'meta', attrs: { name: 'twitter:card', content: 'summary_large_image' } },
      ],
      sidebar: [
        {
          label: 'Product',
          items: [
            { label: 'Overview', link: '/' },
            { label: 'Command set', slug: 'features/commands' },
            { label: 'Data access', slug: 'features/data' },
            { label: 'Security', slug: 'features/security' },
            { label: 'Test project', slug: 'test-project' },
            { label: 'Download', slug: 'download' },
          ],
        },
        {
          label: 'Guide',
          items: [
            { label: 'Overview', slug: 'guide' },
            { label: 'Connecting', slug: 'guide/connecting' },
            { label: 'Queries and results', slug: 'guide/queries' },
            { label: 'Large Objects', slug: 'guide/large-objects' },
            { label: 'Errors', slug: 'guide/errors' },
          ],
        },
        {
          label: 'Reference',
          collapsed: true,
          items: [{ autogenerate: { directory: 'reference' } }],
        },
        {
          label: 'Docs',
          items: [
            { label: 'Documentation home', slug: 'docs' },
            ...repoDocs,
          ],
        },
      ],
    }),
  ],
});
