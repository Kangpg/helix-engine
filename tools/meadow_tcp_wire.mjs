// Subset of helix_mmo.proto and HMA1 needed by the loopback load generator.
// Large packed AOI IDs remain opaque; player IDs in this fresh process are small.
import {Buffer} from 'node:buffer';

function vi(n) {
    const out = [];
    while (n > 127) { out.push((n & 127) | 128); n >>>= 7; }
    out.push(n);
    return out;
}

export const kinds = ['move', 'attack', 'look', 'burst', 'recover', 'radar'];
export function packet(seq, tag, body = []) {
    const header = Buffer.from([8,1,16,...vi(seq),tag * 8 + 2,...vi(body.length)]);
    const size = Buffer.alloc(tag >= 13 ? 8 : 4);
    size.writeUInt32BE(size.length - 4 + header.length + body.length);
    if (tag >= 13) size.write('HMA1',4);
    return Buffer.concat([size,header,Buffer.from(body)]);
}

export function move(seq,x,z) {
    const p = Buffer.alloc(20);
    p[0]=10; p[1]=18; p[2]=9; p[11]=25;
    p.writeDoubleLE(x,3); p.writeDoubleLE(z,12);
    return packet(seq,10,p);
}

export function attack(seq,id) {
    return packet(seq,11,[8,...vi(id)]);
}

function fields(b, repeated = 0) {
    let i=0;
    const out=[];
    function number() {
        let n=0;
        for (let k=0; k<10 && i<b.length; ++k) {
            const byte=b[i++];
            n+=(byte & 127)*2**(7*k);
            if (byte<128 && Number.isSafeInteger(n)) return n;
        }
        throw Error('invalid integer');
    }
    while (i<b.length) {
        const tag=number(), key=tag>>3;
        if (!key) throw Error('missing field');
        if ((tag&7)===0) out[key]=number();
        else if ((tag&7)===1) { out[key]=b.readDoubleLE(i); i+=8; }
        else if ((tag&7)===2) {
            const len=number();
            if (len>b.length-i) throw Error('invalid length');
            const value=b.subarray(i,i+len);
            if (key===repeated) (out[key]??=[]).push(value);
            else out[key]=value;
            i+=len;
        } else throw Error('unexpected wire type');
    }
    return out;
}

export function parse(frame) {
    const extra=frame.readUInt32BE(0)===0x484d4131;
    const msg=fields(extra ? frame.subarray(4) : frame);
    if (msg[1]!==1) throw Error('version');
    const seq=msg[2]??0;
    if (msg[10] && !extra) {
        const w=fields(msg[10]);
        if (seq || w[2]!==2 || !w[1]) throw Error('wrong arena');
        return {welcome:w[1]};
    }
    if (msg[11]) return {seq,extra,status:extra ? msg[11] : fields(msg[11])[1]};
    if (extra && msg[13]) {
        const r=fields(msg[13],3);
        return {seq,extra,tick:r[1],population:r[2],nearby:r[3]?.length??0};
    }
    if (!extra && msg[12]) {
        const s=fields(msg[12]), p=fields(s[2]);
        return {seq,extra,tick:s[5],id:s[1],hp:s[3]??0,x:p[1]??0,z:p[3]??0};
    }
    throw Error('missing response');
}
