const encoder = new TextEncoder();
const table = Uint32Array.from({length: 256}, (_, index) => {
    let value = index;
    for (let i = 0; i < 8; i++) value = value & 1 ? 0xedb88320 ^ (value >>> 1) : value >>> 1;
    return value >>> 0;
});

function crc32(value, chunk) {
    for (const byte of chunk) value = table[(value ^ byte) & 255] ^ (value >>> 8);
    return value >>> 0;
}

function validName(name) {
    return typeof name === 'string' && name.length > 0 && !name.includes('\\') &&
        !name.includes(':') && !name.includes('\0') &&
        !name.split('/').some(part => !part || part === '.' || part === '..');
}

export class ZipWriter {
    constructor(destination, {zip64 = false} = {}) {
        this.destination = destination;
        this.zip64 = zip64;
        this.entries = [];
        this.offset = 0;
        this.finished = false;
    }

    async write(bytes) {
        if (this.offset + bytes.byteLength > (this.zip64 ? Number.MAX_SAFE_INTEGER : 0xffffffff))
            throw new Error('This ZIP exceeds the 4 GiB ZIP32 limit.');
        await this.destination.write(bytes);
        this.offset += bytes.byteLength;
    }

    async add(name, data) {
        if (this.finished || (!this.zip64 && this.entries.length >= 65535) ||
            !validName(name) || this.entries.some(entry => entry.name === name))
            throw new Error('Invalid or duplicate filename in the ZIP.');
        const label = encoder.encode(name);
        if (label.length > 65535) throw new Error('Filename is too long for ZIP32.');
        const offset = this.offset;
        const header = new Uint8Array(30 + label.length + (this.zip64 ? 20 : 0));
        const view = new DataView(header.buffer);
        view.setUint32(0, 0x04034b50, true);
        view.setUint16(4, this.zip64 ? 45 : 20, true);
        view.setUint16(6, 0x808, true);
        view.setUint16(8, 0, true);
        view.setUint16(12, 33, true);
        view.setUint16(26, label.length, true);
        if (this.zip64) {
            view.setUint32(18, 0xffffffff, true);
            view.setUint32(22, 0xffffffff, true);
            view.setUint16(28, 20, true);
            view.setUint16(30 + label.length, 1, true);
            view.setUint16(32 + label.length, 16, true);
        }
        header.set(label, 30);
        await this.write(header);
        let size = 0;
        let checksum = 0xffffffff;
        const source = data instanceof Uint8Array ? [data] :
            typeof data.stream === 'function' ? data.stream() : data;
        for await (const part of source) {
            const chunk = part instanceof Uint8Array ? part : new Uint8Array(part);
            if (size + chunk.byteLength > (this.zip64 ? Number.MAX_SAFE_INTEGER : 0xffffffff))
                throw new Error('A file exceeds the 4 GiB ZIP32 limit.');
            size += chunk.byteLength;
            checksum = crc32(checksum, chunk);
            await this.write(chunk);
        }
        const crc = (checksum ^ 0xffffffff) >>> 0;
        const descriptor = new Uint8Array(this.zip64 ? 24 : 16);
        const desc = new DataView(descriptor.buffer);
        desc.setUint32(0, 0x08074b50, true);
        desc.setUint32(4, crc, true);
        if (this.zip64) {
            desc.setBigUint64(8, BigInt(size), true);
            desc.setBigUint64(16, BigInt(size), true);
        } else {
            desc.setUint32(8, size, true);
            desc.setUint32(12, size, true);
        }
        await this.write(descriptor);
        this.entries.push({name, label, offset, size, crc});
    }

    async close() {
        if (this.finished) throw new Error('The ZIP has already been finalized.');
        const start = this.offset;
        if (!this.zip64 && this.entries.length > 65535) throw new Error('Too many files for ZIP32.');
        for (const entry of this.entries) {
            const header = new Uint8Array(46 + entry.label.length + (this.zip64 ? 28 : 0));
            const view = new DataView(header.buffer);
            view.setUint32(0, 0x02014b50, true);
            view.setUint16(4, this.zip64 ? 45 : 20, true);
            view.setUint16(6, this.zip64 ? 45 : 20, true);
            view.setUint16(8, 0x808, true);
            view.setUint16(10, 0, true);
            view.setUint16(14, 33, true);
            view.setUint32(16, entry.crc, true);
            view.setUint32(20, this.zip64 ? 0xffffffff : entry.size, true);
            view.setUint32(24, this.zip64 ? 0xffffffff : entry.size, true);
            view.setUint16(28, entry.label.length, true);
            if (this.zip64) {
                view.setUint16(30, 28, true);
                const extra = 46 + entry.label.length;
                view.setUint16(extra, 1, true);
                view.setUint16(extra + 2, 24, true);
                view.setBigUint64(extra + 4, BigInt(entry.size), true);
                view.setBigUint64(extra + 12, BigInt(entry.size), true);
                view.setBigUint64(extra + 20, BigInt(entry.offset), true);
                view.setUint32(42, 0xffffffff, true);
            } else view.setUint32(42, entry.offset, true);
            header.set(entry.label, 46);
            await this.write(header);
        }
        const directorySize = this.offset - start;
        if (this.zip64) {
            const zip64Offset = this.offset;
            const record = new Uint8Array(56);
            const large = new DataView(record.buffer);
            large.setUint32(0, 0x06064b50, true);
            large.setBigUint64(4, 44n, true);
            large.setUint16(12, 45, true);
            large.setUint16(14, 45, true);
            large.setBigUint64(24, BigInt(this.entries.length), true);
            large.setBigUint64(32, BigInt(this.entries.length), true);
            large.setBigUint64(40, BigInt(directorySize), true);
            large.setBigUint64(48, BigInt(start), true);
            await this.write(record);
            const locator = new Uint8Array(20);
            const location = new DataView(locator.buffer);
            location.setUint32(0, 0x07064b50, true);
            location.setBigUint64(8, BigInt(zip64Offset), true);
            location.setUint32(16, 1, true);
            await this.write(locator);
        }
        const end = new Uint8Array(22);
        const view = new DataView(end.buffer);
        view.setUint32(0, 0x06054b50, true);
        view.setUint16(8, this.zip64 ? 65535 : this.entries.length, true);
        view.setUint16(10, this.zip64 ? 65535 : this.entries.length, true);
        view.setUint32(12, this.zip64 ? 0xffffffff : directorySize, true);
        view.setUint32(16, this.zip64 ? 0xffffffff : start, true);
        await this.write(end);
        this.finished = true;
        await this.destination.close();
    }
}
