// Repack the installed app icons after replacing Assets/Brand/Apex.png.
// Requires Node and ImageMagick 7 on PATH. No build-time dependencies.
// Run "node Scripts/pack_launcher_icons.mjs --check" with the same ImageMagick
// version to compare generated assets to the files used by desktop and Android.
import { execFileSync } from 'node:child_process';
import { readFileSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

const core = new URL('../', import.meta.url);
const master = new URL('Assets/Brand/Apex.png', core);
const input = fileURLToPath(master);
const source = readFileSync(master);
if (source.toString('ascii', 1, 4) !== 'PNG' || source.readUInt32BE(16) !== 1024
    || source.readUInt32BE(20) !== 1024 || source[24] !== 8 || source[25] !== 2)
    throw new Error('The Apple/Projucer master must be a 1024-square RGB PNG without alpha.');

function png(size, canvas = size) {
    return execFileSync('magick', [
        input, '-strip', '-resize', size + 'x' + size,
        '-background', 'black', '-gravity', 'center', '-extent', canvas + 'x' + canvas,
        '-depth', '8', '-define', 'png:compression-level=9', 'PNG24:-',
    ]);
}

// Keep all nine native Windows/DPI variants, including the 20px and 40px sizes.
// ICO stores a zero in each byte of the dimensions field to indicate 256px.
function ico() {
    const sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256];
    const header = Buffer.alloc(6 + sizes.length * 16);
    header.writeUInt16LE(1, 2);
    header.writeUInt16LE(sizes.length, 4);
    let offset = header.length;
    const images = sizes.map((size, i) => {
        const bytes = png(size);
        const entry = 6 + i * 16;
        header[entry] = header[entry + 1] = size & 255;
        header.writeUInt16LE(32, entry + 6);
        header.writeUInt32LE(bytes.length, entry + 8);
        header.writeUInt32LE(offset, entry + 12);
        offset += bytes.length;
        return bytes;
    });
    return Buffer.concat([header, ...images]);
}

for (const [path, bytes] of [
    ['Builds/VisualStudio2026/icon.ico', ico()],
    ['Assets/Brand/android/mipmap-nodpi/apex_launcher.png', png(192)],
    // Preserve the adaptive icon's padded foreground across launcher masks.
    ['Assets/Brand/android/drawable-nodpi/apex_mark.png', png(220, 432)],
]) {
    const target = new URL(path, core);
    if (process.argv.includes('--check')) {
        if (!readFileSync(target).equals(bytes)) throw new Error('Stale icon: ' + path);
    } else {
        writeFileSync(target, bytes);
    }
}
