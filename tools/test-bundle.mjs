import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {mkdtempSync,writeFileSync,readFileSync,rmSync} from 'node:fs';
import {resolve,join,dirname} from 'node:path';
import {tmpdir} from 'node:os';
const tool=resolve(process.argv[2] ?? '../depth','tools/embed-image.mjs');
const root=resolve(tmpdir()),temporary=mkdtempSync(join(root,'neo-bundle-'));
try {
    const source=join(temporary,'source.neo'),manifest=join(temporary,'bundle.json'),output=join(temporary,'image.inc');
    writeFileSync(source,'(warp 1 (entry app start) (object app (handler start 7)))');
    const run=()=>spawnSync(process.execPath,[tool,source,output,'app','manager',manifest],{encoding:'utf8',windowsHide:true});
    const describe=images=>writeFileSync(manifest,JSON.stringify({format:'neo.bundle/1',images}));
    describe([{name:'second.neo',source:'source.neo'}]);
    let result=run(); assert.ifError(result.error); assert.equal(result.status,0,result.stderr);
    assert.match(readFileSync(output,'utf8'),/neo_bundle_count = 2;/);
    assert.match(readFileSync(output,'utf8'),/second\.neo/);
    for (const images of [
        [{name:'image.neo',source:'source.neo'}],
        [{name:'../escape.neo',source:'source.neo'}],
        Array.from({length:8},(_,i)=>({name:`extra${i}.neo`,source:'source.neo'})),
    ]) { describe(images); assert.notEqual(run().status,0); }
    describe([{name:'binary.neo',source:'source.neo'}]);
    writeFileSync(source,Buffer.from([0])); assert.notEqual(run().status,0);
    writeFileSync(source,'x'.repeat(65537)); assert.notEqual(run().status,0);
    writeFileSync(source,Buffer.from([0xff])); assert.notEqual(run().status,0);
    console.log('PASS bundle manifest: multiple inert sources, relative paths, duplicate/name/count/size/NUL/UTF-8 rejection');
} finally {
    assert.equal(dirname(temporary),root); assert.ok(temporary.startsWith(join(root,'neo-bundle-')));
    rmSync(temporary,{recursive:true,force:true});
}
