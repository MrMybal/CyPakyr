import { readFile, mkdir, copyFile, writeFile } from 'node:fs/promises';
import { createHash } from 'node:crypto';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';
import { spawnSync } from 'node:child_process';

const root = dirname(fileURLToPath(import.meta.url));
const command = process.argv[2] ?? 'build';
if (!['build', 'check'].includes(command)) throw new Error('Expected build or check');
const pkg = JSON.parse(await readFile(join(root, 'node_modules/cydoc/package.json'), 'utf8'));
if (pkg.version !== '0.2.0') throw new Error(`CyDoc 0.2.0 required; found ${pkg.version}`);
const provenance = JSON.parse(await readFile(join(root, 'vendor/provenance.json'), 'utf8'));
const archive = await readFile(join(root, 'vendor/cydoc-0.2.0.tgz'));
if (createHash('sha256').update(archive).digest('hex') !== provenance.sha256) {
  throw new Error('CyDoc package checksum does not match vendor/provenance.json');
}
const result = spawnSync(process.execPath, ['node_modules/cydoc/tools/cli.mjs', command, 'cydoc.config.json'], {
  cwd: root, stdio: 'inherit'
});
if (result.error) throw result.error;
if (result.status !== 0) process.exit(result.status ?? 1);
const readerPath = join(root, '../Documentation/Documentation.html');
const reader = (await readFile(readerPath, 'utf8'))
  .replace('<html lang="fr">', '<html lang="en">')
  .replace('<title>CyDoc — Documentation</title>', '<title>CyPakyr — Documentation</title>')
  .replace('CyDoc — votre documentation, partout. Lecteur local et multilingue pour vos applications.',
    'CyPakyr: virtual files, archives, asynchronous I/O and UUID assets. English and French manual.')
  .replace('Activez JavaScript pour utiliser le lecteur de documentation CyDoc.',
    'Enable JavaScript to read this manual. Activez JavaScript pour lire ce manuel.');
await writeFile(readerPath, reader);
const notices = join(root, '../Documentation/DocData/licenses');
await mkdir(notices, { recursive: true });
for (const [name, license] of [['cydoc', 'LICENSE'], ['marked', 'LICENSE.md'], ['prismjs', 'LICENSE'], ['esbuild', 'LICENSE.md']]) {
  await copyFile(join(root, 'node_modules', name, license), join(notices, `${name}.txt`));
}
await writeFile(join(root, '../Documentation/DocData/toolchain.json'), JSON.stringify({
  generator: 'CyDoc', version: pkg.version, packageSha256: provenance.sha256
}, null, 2) + '\n');
