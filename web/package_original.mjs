import {indexFiles, missingFiles} from './folder.mjs';
import {ZipWriter} from './zip.mjs';

export async function packageOriginal({target, files, destination, progress = () => {}}) {
    if (!['linux', 'windows'].includes(target))
        throw new Error('Unknown PC target.');
    const original = indexFiles(files);
    const missing = missingFiles(original);
    if (missing.length)
        throw new Error(`Missing original files: ${missing.join(', ')}`);
    const archive = new ZipWriter(destination, {zip64: true});
    try {
        const note = `SARewrite ${target} original assets\n\n` +
            'This archive contains only unmodified original game files, without an executable. ' +
            'A separate experimental PC world viewer can be built from the repository; ' +
            'this ZIP alone is not a playable release.\n';
        await archive.add('README.txt', new TextEncoder().encode(note));
        let count = 0;
        for (const [path, file] of [...original].sort(([a], [b]) => a.localeCompare(b))) {
            await archive.add(`game/${path}`, file);
            count++;
            if (count % 50 === 0) progress(`ZIP: ${count}/${original.size} files`);
        }
        await archive.close();
        progress(`ZIP: ${count}/${original.size} files`);
    } catch (error) {
        if (destination.abort) await destination.abort();
        throw error;
    }
}
