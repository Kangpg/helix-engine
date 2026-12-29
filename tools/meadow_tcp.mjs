// Local only. Run an isolated copy of the Helix sample on a fresh loopback port.
import {spawn} from 'node:child_process';
import {once} from 'node:events';
import {createInterface} from 'node:readline';
import {createConnection,createServer} from 'node:net';
import {mkdirSync,writeFileSync} from 'node:fs';
import {join,resolve} from 'node:path';
import {setTimeout as sleep} from 'node:timers/promises';
import {attack,kinds,move,packet,parse} from './meadow_tcp_wire.mjs';

const [exe,config,out,rounds='3',cycles='40',sessions='4096',suite='spatial']=process.argv.slice(2);
const n=Number(sessions), waves=Number(cycles), host='127.0.0.1', bots=3840;
const interval=250, groups=16, warmup=10, now=()=>performance.now();
const four = suite==='four-pairs' || suite==='four-raid';
const orders=four ? [[3,0,1,2],[0,1,2,3],[1,2,3,0],[2,3,0,1],[3,2,1,0],[2,1,0,3]] : [[0,1,2],[1,2,0],[2,0,1],[2,1,0],[1,0,2],[0,2,1]];
const raid=['raid','probe','four-raid'].includes(suite), diagnostics=suite==='probe' || suite==='probe-pairs';
const models=four ? ['room','locked','sector','resource'] : suite==='original' ? ['room','parallel','graph'] : ['room','locked','sector'];
function check(ok,why) { if (!ok) throw Error(why); }
check(exe && config && out && Number.isInteger(+rounds) && +rounds>=1 && +rounds<=6 &&
      Number.isInteger(waves) && waves>=5 && waves<=300 && waves%5===0 &&
      n>=32 && n<=4096 && n%32===0 && ['spatial','original','raid','probe','probe-pairs','four-pairs','four-raid'].includes(suite) && (!raid || n%64===0),
      'node meadow_tcp.mjs server.exe meadow-tcp.toml new_dir [rounds=3] [cycles=40] [sessions=4096] [spatial|original|raid|probe|probe-pairs|four-pairs|four-raid]');
mkdirSync(out);
const runRows=[];
function stats(a) {
    a.sort((x,y)=>x-y);
    const p=q=>+(a[Math.ceil(a.length*q)-1]??0).toFixed(3);
    return {count:a.length,p50:p(.5),p95:p(.95),p99:p(.99),max:p(1)};
}
async function run(round,model,layout='pairs') {
    const instrument=diagnostics && model==='locked';
    const name=raid ? layout+'-'+model : model;
    const probe=createServer();
    probe.listen(0,host);
    await once(probe,'listening');
    const port=probe.address().port;
    await new Promise(done=>probe.close(done));
    const env=Object.fromEntries(Object.entries(process.env).filter(([k])=>!k.toUpperCase().startsWith('HELIX_')));
    Object.assign(env,{HELIX_NETWORK__IP:host,HELIX_NETWORK__PORT:String(port),HELIX_NETWORK__TRANSPORT:'tcp',
        HELIX_PROTOCOL__SERIALIZER:'protobuf',HELIX_MMO__EXECUTION:'meadow_'+model,HELIX_CLUSTER__ENABLED:'false'});
    const child=spawn(resolve(exe),[resolve(config),raid?'--raid-stats':'--arena-stats',...(instrument?['--probe-locks']:[])],{env,windowsHide:true,stdio:['ignore','pipe','pipe']});
    const ticks=[], peers=[], samples=Object.fromEntries(kinds.map(k=>[k,[]])), drift=[], observations=[], live=[];
    let error,closing=false,modeOk=false,connected=0,pending=0,sent=0,replies=0,bytes=0,rx=0,radars=0,checks=0;
    const fail=e=>{if (!closing) error??=e;};
    child.on('error',fail);
    child.on('exit',code=>fail(Error('server exited '+code)));
    child.stderr.on('data',b=>console.error(b.toString().slice(0,300)));
    createInterface({input:child.stdout}).on('line',line=>{
        if (line==='world_execution=meadow_'+model) modeOk=true;
        if (line.startsWith('T,')) ticks.push(line.substring(2).split(',').map(Number));
        else if (/error|failure/i.test(line)) console.warn(line);
    });
    async function waitFor(test,label) {
        const deadline=now()+15000;
        while (!test()) {
            if (error) throw error;
            check(now()<deadline,label+' timeout connections='+connected+' outstanding='+pending);
            await sleep(3);
        }
        if (error) throw error;
    }
    function respond(p,r,length) {
        if (r.welcome) {
            check(!p.id,'duplicate welcome');
            p.id=r.welcome;
            connected++;
            return;
        }
        const item=p.requests.get(r.seq);
        check(item && r.extra===(item.tag>=13),'request mismatch');
        const {tag,start,timed,watch}=item;
        p.requests.delete(r.seq);
        pending--;
        if (tag===12) {
            check(r.id===p.id && r.tick && r.hp>=0 && r.hp<=100,'bad Look');
            p.state=r;
            if (watch?.live) {
                if (!watch.done && r.x===watch.x && r.z===watch.z) {
                    live.push(now()-watch.start);
                    watch.done=true;
                }
            } else if (watch) {
                if (r.x===watch.x && r.z===watch.z) observations.push(now()-watch.start);
                else {
                    check(now()-watch.start<interval,'probe missed movement window');
                    setTimeout(()=>{ if (!closing && !error) send(p,12,false,watch); },5);
                }
            }
        } else if (tag===15) {
            check(r.population===bots && r.tick && r.nearby<=16,'bad radar');
            if (timed && r.nearby>0) radars++;
        } else check(r.status===1,'unexpected status '+r.status+' for '+tag);
        if (timed) {
            samples[kinds[tag-10]].push(now()-start);
            replies++; rx+=length;
        }
    }
    function connect() {
        const socket=createConnection({host,port});
        const p={socket,id:0,seq:0,requests:new Map(),tail:Buffer.alloc(0)};
        peers.push(p);
        socket.setNoDelay(true);
        socket.on('error',fail);
        socket.on('close',()=>fail(Error('lost connection '+p.id)));
        socket.on('data',chunk=>{
            if (closing || error) return;
            try {
                let buf=p.tail.length ? Buffer.concat([p.tail,chunk]) : chunk;
                while (buf.length>=4) {
                    const size=buf.readUInt32BE();
                    check(size>=4 && size<=1048576,'frame size');
                    if (buf.length<size+4) break;
                    respond(p,parse(buf.subarray(4,4+size)),size+4);
                    buf=buf.subarray(size+4);
                }
                p.tail=buf;
            } catch(e) { fail(e); }
        });
    }
    function encode(p,tag,timed,watch,target=p.target) {
        const seq=++p.seq;
        const buf=tag===10 ? move(seq,p.x,p.z) : tag===11 ? attack(seq,target) : packet(seq,tag);
        p.requests.set(seq,{tag,timed,watch,start:now()});
        pending++;
        if (timed) { sent++; bytes+=buf.length; }
        return buf;
    }
    function send(p,tag,timed=false,watch=null) { p.socket.write(encode(p,tag,timed,watch)); }
    function position(p,i,w) {
        p.x=(i%64-31.5)*3.75+Math.sin(.29*w+(i>>1)) * 3;
        p.z=((i>>6)-31.5)*3.75+Math.cos(.21*w+(i>>1)) * 3;
        // In both raid layouts the same 16 of each 64 players are in range of the origin.
        if (raid && i%64<16) {
            p.x=(i%64-7.5)*2.4+Math.sin(.29*w+(i>>1))*2;
            p.z=((i>>6)-31.5)*1.2+Math.cos(.21*w+(i>>1))*2;
        }
    }
    async function drive(count,timed) {
        const start=now();
        for (let w=0; w<count; ++w) {
            let watch;
            for (let g=0; g<groups; ++g) {
                const due=start+(w+g/groups)*interval;
                if (due>now()) await sleep(due-now());
                if (error) throw error;
                if (timed) drift.push(now()-due);
                // One sampled mover per wave. Use a fixed number of Look probes for all models.
                if (timed && g>0 && g<=12) send(peers[0],12,true,watch);
                const lo=g*n/groups, hi=lo+n/groups;
                for (let i=lo; i<hi; ++i) {
                    const p=peers[i];
                    position(p,i,timed ? w+warmup : w);
                    if (timed && i===0) watch={live:true,start:now(),x:p.x,z:p.z};
                    const action=[11,14,13,12,15][((i>>1)+w)%5];
                    const frames=[encode(p,10,timed),encode(p,action,timed)];
                    if (raid && i%64<16) {
                        const target=2**28+(layout==='focus'?0:(i>>6));
                        for (let j=0;j<4;j++) frames.push(encode(p,11,timed,null,target));
                    }
                    p.socket.write(Buffer.concat(frames));
                }
            }
        }
        const left=start+count*interval-now();
        if (left>0) await sleep(left);
        await waitFor(()=>pending===0,'drain');
        return now()-start;
    }
    try {
        await waitFor(()=>modeOk && ticks.length>=2,'server');
        for (let i=0;i<n;i+=128) {
            const end=Math.min(i+128,n);
            for (let j=i;j<end;j++) connect();
            await waitFor(()=>connected===end,'welcome');
        }
        peers.sort((a,b)=>a.id-b.id);
        check(new Set(peers.map(p=>p.id)).size===n,'duplicate ID');
        for (let i=0;i<n;i++) peers[i].target=peers[i^1].id;
        const full=t=>t?.[2]===n+bots+(raid?64:0) && t[9]===bots;
        await waitFor(()=>full(ticks.at(-1)),'population');
        console.log(round,name,'CONNECTED',n,'AI',bots);
        await drive(warmup,false);
        const begin=Date.now();
        const elapsed=await drive(waves,true);
        const end=Date.now();
        check(sent===(n*(raid?3:2)+12)*waves && sent===replies && radars>0 && live.length===waves,'incomplete replies');
        await sleep(180);
        const measured=ticks.filter(t=>t[0]>=begin && t[0]<end);
        check(measured.length>5 && measured.every(full) && measured.some(t=>t[11]>0 && t[13]>0),'incomplete tick data');
        for (let i=0;i<n;i+=128) {
            for (const p of peers.slice(i,i+128)) send(p,12);
            await waitFor(()=>pending===0,'final position');
        }
        for (const p of peers) {
            check(p.x===p.state.x && p.z===p.state.z && (p.state.hp===100 || p.state.hp===90),'position or HP mismatch '+p.id);
            checks++;
        }
        // Separate motion-to-state check under the same connected population, after the timed stream.
        for (let i=0;i<12;i++) {
            const p=peers[i];
            p.x+=.25;
            const watch={start:now(),x:p.x,z:p.z};
            send(p,10); send(p,12,false,watch);
            await waitFor(()=>observations.length===i+1 && pending===0,'motion');
            await sleep((i*17)%53);
        }
        check(peers.every(p=>!p.socket.destroyed) && full(ticks.at(-1)),'lost session');
        const extra=raid ? {layout,instrument,damage:ticks.at(-1)[21],targets:ticks.at(-1)[22]} : instrument ? {layout,instrument} : {};
        if (raid) {
            check(extra.damage===n*(waves+warmup)*10 && extra.targets===(layout==='focus'?1:n/64),'raid damage '+JSON.stringify(extra));
            if (instrument) {
                const sum=i=>measured.reduce((a,t)=>a+t[i],0);
                check(sum(18)>0 && sum(19)<=sum(18) && sum(15)>=sum(18),'probe totals');
                console.log('target tries/misses/wait(ms)',sum(18),sum(19),sum(20)/1e6);
            }
        }
        const data={round,model,...(four?{layout,instrument}:{}),...extra,live:stats(live),sessions:n,damaged:peers.filter(p=>p.state.hp===90).length,bots,port,begin,end,ms:+elapsed.toFixed(3),sent,replies,bytes,rx,
            checks,radars,rps:Math.round(sent*1000/elapsed),drift:stats(drift),after:stats(observations),
            packet:Object.fromEntries(kinds.map(k=>[k,stats(samples[k])])),
            ack:stats(['move','attack','recover','burst'].flatMap(k=>samples[k])),
            tick:stats(measured.map(t=>t[3])),ai:stats(measured.map(t=>t[4])),
            period:stats(measured.slice(1).map((t,i)=>t[0]-measured[i][0])),
            totals:measured[0].map((_,i)=>measured.reduce((s,t)=>s+t[i],0))};
        const header='start_ms,tick,entities,tick_us,ai_us,jobs,processed,applied,rejected,thoughts,candidates,bot_hits,bot_recovers,burst_hits,respawns'+
            (raid||instrument?',lock_attempts,lock_misses,wait_ns,target_attempts,target_misses,target_wait_ns,raid_damage,targets_damaged':'');
        writeFileSync(join(out,round+'-'+name+'.csv'),[header,...measured.map(row=>row.join(','))].join('\n')+'\n');
        runRows.push(data);
        writeFileSync(join(out,'runs.json'),JSON.stringify(runRows,null,2));
        console.log(round,name,'PASS',checks,'rps',data.rps,'tick_us',data.tick.p50,data.tick.p95,'ACK_ms',data.ack.p50,data.ack.p95,'drift',data.drift.p95);
    } finally {
        closing=true;
        if (child.exitCode===null && child.kill()) await once(child,'exit');
        for (const p of peers) p.socket.destroy();
    }
}

for (let i=0;i<+rounds;i++) {
    if (!raid) {
        for (const index of (diagnostics?[1]:orders[i])) await run(i+1,models[index]);
        continue;
    }
    for (const index of (diagnostics?[1]:orders[i])) {
        const layouts=(i+index)%2 ? ['focus','spread'] : ['spread','focus'];
        for (const layout of layouts) await run(i+1,models[index],layout);
    }
}
