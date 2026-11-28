// Raw LZ4 block encoder. Keep the final five bytes as literals per the block format.
export function compressBlock(input) {
    const previous = new Int32Array(1 << 16).fill(-1);
    const output = Buffer.allocUnsafe(input.length + Math.ceil(input.length / 255) + 16);
    let out = 0;
    let anchor = 0;
    let pos = 0;
    function writeLength(length) {
        while (length >= 255) {
            output[out++] = 255;
            length -= 255;
        }
        output[out++] = length;
    }
    function literals(start, end) {
        input.copy(output, out, start, end);
        out += end - start;
    }
    while (pos <= input.length - 12) {
        const word = input.readUInt32LE(pos);
        const key = Math.imul(word, 0x9e3779b1) >>> 16;
        const match = previous[key];
        previous[key] = pos;
        if (match < 0 || pos - match > 65535 || input.readUInt32LE(match) !== word) {
            pos++;
            continue;
        }
        let length = 4;
        while (pos + length < input.length - 5 && input[pos + length] === input[match + length]) length++;
        const literalLength = pos - anchor;
        output[out++] = (Math.min(literalLength, 15) << 4) | Math.min(length - 4, 15);
        if (literalLength >= 15) writeLength(literalLength - 15);
        literals(anchor, pos);
        output.writeUInt16LE(pos - match, out);
        out += 2;
        if (length >= 19) writeLength(length - 19);
        pos += length;
        anchor = pos;
    }
    const remaining = input.length - anchor;
    output[out++] = Math.min(remaining, 15) << 4;
    if (remaining >= 15) writeLength(remaining - 15);
    literals(anchor, input.length);
    return output.subarray(0, out);
}
