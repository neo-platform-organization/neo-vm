// Public CLI tests. This suite does not import compiler internals or its fixtures.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {mkdtempSync,writeFileSync,readFileSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {resolve,join,dirname} from 'node:path';
const exe=resolve(process.argv[2]);
const temporaryRoot=resolve(tmpdir()),directory=mkdtempSync(join(temporaryRoot,'neo-conformance-'));
let checks=0;
function invoke(command,source,input,args=[],filename) {
    const file=join(directory,filename ?? (command==='run-weft' || command==='weft' ? 'case.weft' : 'case.neo'));
    writeFileSync(file,source);
    const result=spawnSync(exe,[command,file,...args],{input,encoding:'utf8',windowsHide:true,timeout:15000,maxBuffer:1024*1024});
    assert.ifError(result.error); return result;
}
function passes(id,source,expected,command='run',input) {
    const result=invoke(command,source,input);
    assert.equal(result.status,0,`${id}: ${result.stderr}`);
    assert.equal(result.stdout.replaceAll('\r','').trimEnd(),expected,id); ++checks;
}
function rejects(id,source,command='run') {
    const result=invoke(command,source);
    assert.equal(result.status,1,`${id}: malformed/unsupported program executed`);
    assert.equal(result.stdout,'',`${id}: failed run published output`);
    assert.ok(result.stderr.trim(),`${id}: missing diagnostic`); ++checks;
    return result;
}
const graph=body=>`(warp 1 (entry app start) (object app ${body}))`;
const calculation=expression=>graph(`(knight calculate ${expression}) (handler start (call self calculate))`);
try {
    function compilation(source) {
        const result=invoke('compile-info',source);
        assert.equal(result.status,0,result.stderr);
        return Object.fromEntries(result.stdout.trim().split(/\r?\n/).map(line=>{
            const [key,value]=line.split(' '); return [key,Number(value)];
        }));
    }
    const compact=compilation(graph('(handler start 42)'));
    assert.equal(compact['value-records'],1);
    assert.ok(compact['staging-bytes']<compact['staging-limit-bytes']/100); ++checks;
    const unused=compilation(graph('(handler start 42) '+Array.from({length:60},(_,i)=>`(handler unused-${i} (text-length "unused"))`).join(' ')));
    assert.ok(unused.cells>compact.cells);
    assert.equal(unused['staging-bytes'],compact['staging-bytes']); ++checks;
    const rich=compilation(graph('(handler start 42) '+Array.from({length:16},(_,i)=>`(slot text-${i} "value")`).join(' ')));
    assert.equal(rich['value-records'],17); assert.ok(rich['staging-bytes']>compact['staging-bytes']); ++checks;
    const inert=compilation(graph('(handler start (while 1 0))'));
    assert.ok(inert['native-code-bytes']>0); ++checks;
    const cloneText=graph('(slot text "original") (handler start 0) (handler reading (return-text (get self text))) '+
        '(handler change (set-text self text "changed"))');
    passes('MAP-01 clone/delete keep independent value records',cloneText,
        'revision 2\nresult "original"\nresult 7\nresult "original"\nresult "changed"\nrevision 3\nresult "original"',
        'session','clone 1 app twin\nreceive-text twin reading\nsend twin change\nreceive-text app reading\nreceive-text twin reading\ndelete 2 twin\nreceive-text app reading\nquit\n');
    passes('NUM-01 checked arithmetic',calculation('(+ (* 6 7) (- 9 9))'),'42');
    passes('NUM-02 signed minimum',calculation('(- -2147483647 1)'),'-2147483648');
    rejects('NUM-03 overflow',calculation('(+ 2147483647 1)'));
    passes('CTL-01 integer condition',graph('(handler start (if -7 42 9))'),'42');
    passes('CTL-02 false without alternative',graph('(handler start (if 0 9))'),'0');
    passes('OBJ-01 actual delegated receiver',
        '(warp 1 (entry app start) (object app (delegate @prototype) (slot value 7) (handler start (send self reading))) '+
        '(object prototype (slot value 1) (handler reading (get self value))))','7');
    rejects('OBJ-02 duplicate identity','(warp 1 (entry app start) (object app (handler start 1)) (object app (handler start 2)))');
    rejects('OBJ-03 delegation cycle','(warp 1 (entry app start) (object app (delegate @other) (handler start 1)) (object other (delegate @app)))');
    rejects('PURE-01 mutation from Knight',graph('(slot value 0) (knight bad (set self value 1)) (handler start (call self bad))'));
    rejects('CALL-01 wrong arity',graph('(knight id value value) (handler start (call self id))'));
    passes('CALL-02 pure function composition',graph('(knight add x y (+ x y)) (knight twice x (call @app add x x)) (handler start (call self twice 21))'),'42');
    const recursive=rejects('CALL-03 recursion is not implemented',graph('(knight repeat value (call @app repeat value)) (handler start (call self repeat 1))'));
    assert.match(recursive.stderr,/compilation depth/);
    passes('TX-01 failed send preserves state',graph('(slot value 0) (knight add x y (+ x y)) '+
        '(handler start 0) (handler fail (do (set self value 9) (call self add 2147483647 1))) (handler reading (get self value))'),
        'error integer overflow\nresult 0','session','send app fail\nsend app reading\nquit\n');
    const pure=calculation('(+ 19 23)');
    const projected=invoke('source',pure); assert.equal(projected.status,0,projected.stderr);
    passes('VIEW-01 Weft projection executes same graph',projected.stdout,'42','run-weft');
    passes('VIEW-02 Warp serialization round trip',pure,'42','roundtrip');
    passes('SEQ-01 bytes remain arbitrary',graph('(handler start (bytes-at #ff00 0))'),'255');
    passes('SEQ-02 vector indexing',graph('(handler start (vector-at [9, -7, 3] 1))'),'-7');
    passes('SEQ-03 current negative-index sentinel',graph('(handler start (vector-at [9] -1))'),'-1');
    passes('SEQ-04 current upper-bound sentinel',graph('(handler start (bytes-at #ff00 2))'),'-1');

    // Exercise constructed values through the public boundary, not just their
    // lengths. This catches raw-data/token disagreements and lost elements.
    const bytesResult=(id,expression,hex)=>passes(id,
        graph(`(handler start 0) (handler reading (return-bytes ${expression}))`),
        'result #'+hex,'session','receive-bytes app reading\nquit\n');

    bytesResult('BYT-01 binary concat','(bytes-concat #00ff #80c0)','00ff80c0');
    bytesResult('BYT-02 empty concat','(bytes-concat # #)','');
    bytesResult('BYT-03 binary slice','(bytes-slice #00ff80c0 1 2)','ff80');
    bytesResult('BYT-04 empty end slice','(bytes-slice #ff 1 0)','');
    bytesResult('BYT-05 nested construction','(bytes-concat (bytes-slice #00ff80 1 2) #00)','ff8000');

    for (const expression of ['(bytes-slice #ff -1 0)','(bytes-slice #ff 0 -1)',
                              '(bytes-slice #ff 2 0)','(bytes-slice #ff 0 2)']) {
        const denied=rejects('BYT-06 invalid range '+expression,
            calculation(`(bytes-length ${expression})`));
        assert.match(denied.stderr,/sequence index out of bounds/);
    }

    bytesResult('BYT-07 full capacity',`(bytes-concat #${'ff'.repeat(511)} #)`,'ff'.repeat(511));
    rejects('BYT-08 capacity exceeded',calculation(`(bytes-length (bytes-concat #${'ff'.repeat(511)} #00))`));
    rejects('BYT-09 text is not bytes',calculation('(bytes-length (bytes-concat "x" #00))'));

    const pureBytes=graph('(knight join a b (return-bytes (bytes-concat a b))) '+
        '(handler start (bytes-at (call-bytes self join #00 #ff) 1))');
    passes('BYT-10 pure byte composition',pureBytes,'255');
    const bytesView=invoke('source',pureBytes);
    assert.equal(bytesView.status,0,bytesView.stderr);
    passes('BYT-11 Weft round trip',bytesView.stdout,'255','run-weft');

    passes('VEC-01 computed elements',calculation('(vector-at (vector (+ 1 2) (* 6 7) -9) 1)'),'42');
    passes('VEC-02 empty construction',calculation('(vector-length (vector))'),'0');
    passes('VEC-03 full construction',calculation(`(vector-length (vector ${Array(31).fill('1').join(' ')}))`),'31');
    rejects('VEC-04 element limit',calculation(`(vector-length (vector ${Array(32).fill('1').join(' ')}))`));
    passes('VEC-05 canonical result',graph('(handler start 0) '+
        '(knight values (return-vector (vector -2147483648 2147483647 (+ 2 3)))) '+
        '(handler reading (return-vector (call-vector self values)))'),
        'result [-2147483648, 2147483647, 5]','session','receive-vector app reading\nquit\n');

    passes('VEC-06 vector concat',calculation('(vector-at (vector-concat [1, -7] (vector 42)) 2)'),'42');
    passes('VEC-07 vector slice',calculation('(vector-at (vector-slice [1, -7, 42] 1 2) 0)'),'-7');
    passes('VEC-08 nested vector operations',calculation(
        '(vector-length (vector-concat (vector-slice [1, 2, 3] 1 2) (vector 4 5)))'),'4');
    passes('VEC-09 empty end slice',calculation('(vector-length (vector-slice [1] 1 0))'),'0');

    for (const expression of ['(vector-slice [1] -1 0)','(vector-slice [1] 0 -1)',
                              '(vector-slice [1] 2 0)','(vector-slice [1] 0 2)']) {
        const denied=rejects('VEC-10 invalid range '+expression,
            calculation(`(vector-length ${expression})`));
        assert.match(denied.stderr,/sequence index out of bounds/);
    }

    rejects('VEC-11 concat capacity',calculation(
        `(vector-length (vector-concat (vector ${Array(31).fill('1').join(' ')}) [2]))`));
    rejects('VEC-12 byte/vector mismatch',calculation('(vector-length (vector-concat #00 [1]))'));

    const vectorState=graph('(slot values [1]) (handler start 0) '+
        '(handler change (set-vector self values (vector-concat (get self values) [2, 3]))) '+
        '(handler reading (return-vector (get self values)))');
    passes('VEC-13 persisted construction',vectorState,'result 3\nresult [1, 2, 3]',
        'session','send app change\nreceive-vector app reading\nquit\n');

    const binaryState=graph('(slot values #01) (handler start 0) '+
        '(handler change (set-bytes self values (bytes-concat (get self values) #00ff))) '+
        '(handler reading (return-bytes (get self values)))');
    passes('BYT-12 persisted construction',binaryState,'result 3\nresult #0100ff',
        'session','send app change\nreceive-bytes app reading\nquit\n');

    // Construction is native, but the byte range is still a language rule.
    // In particular, -1 must not quietly become 255 at a narrowing store.
    passes('BYT-13 computed bytes',calculation('(bytes-at (bytes 0 (+ 250 5) 128) 1)'),'255');
    bytesResult('BYT-14 empty byte constructor','(bytes)','');
    bytesResult('BYT-15 byte constructor boundaries','(bytes 0 255 128 1)','00ff8001');
    for (const value of [-1,256,2147483647]) {
        const denied=rejects('BYT-16 invalid element '+value,
            calculation(`(bytes-length (bytes ${value}))`));
        assert.match(denied.stderr,/byte value out of bounds/);
    }

    // Failure after a staged write must publish neither the write nor a
    // partially built value. Read back through the normal message interface.
    const failedBytes=graph('(slot value 7) (slot data #aa) '+
        '(handler start 0) (handler reading (return-bytes (get self data))) '+
        '(handler number (get self value)) '+
        '(handler fail (do (set self value 9) (set-bytes self data (bytes-slice #ff 0 2))))');
    passes('BYT-17 construction failure rollback',failedBytes,
        'error sequence index out of bounds\nresult 7\nresult #aa',
        'session','send app fail\nsend app number\nreceive-bytes app reading\nquit\n');

    const capture=graph('(slot value [1]) (handler start 0) '+
        '(handler change (do (set-vector self value [9]) (return-vector [2]))) '+
        '(handler reading (return-vector (vector-concat (get self value) (send-vector self change))))');
    passes('VEC-14 left operand captured before mutation',capture,'result [1, 2]',
        'session','receive-vector app reading\nquit\n');

    const collectionView=invoke('source',calculation(
        '(vector-at (vector-slice (vector-concat (vector 1 2) [3]) 1 2) 1)'));
    assert.equal(collectionView.status,0,collectionView.stderr);
    passes('VEC-15 Weft collection round trip',collectionView.stdout,'3','run-weft');

    const textResult=(id,expression,value)=>passes(id,
        graph(`(handler start 0) (handler reading (return-text ${expression}))`),
        'result '+JSON.stringify(value),'session','receive-text app reading\nquit\n');
    textResult('TXT-01 concat','(text-concat "hello " "λ🙂")','hello λ🙂');
    textResult('TXT-02 escaped concat',`(text-concat ${JSON.stringify('"\\\n')} ${JSON.stringify('\t\r')})`,'"\\\n\t\r');
    textResult('TXT-03 scalar slice','(text-slice "aλ🙂z" 1 2)','λ🙂');
    textResult('TXT-04 empty end slice','(text-slice "λ🙂" 2 0)','');
    textResult('TXT-05 nested constructors','(text-concat (text-slice "aλ🙂z" 1 2) (text-concat "!" "?"))','λ🙂!?');
    passes('TXT-06 byte length unchanged',calculation('(text-length (text-concat "a" "λ"))'),'3');
    passes('TXT-07 scalar count',calculation('(text-scalar-length "aλ🙂é")'),'5');
    passes('TXT-08 scalar value',calculation('(text-scalar-at "aλ🙂z" 2)'),'128578');
    passes('TXT-09 empty count',calculation('(text-scalar-length "")'),'0');
    for (const value of ['A','\n','é','\u07ff','\u0800','\ud7ff','\ue000','\uffff','\u{10000}','\u{10ffff}']) {
        passes('TXT-21 scalar decoding boundary '+value,calculation(`(text-scalar-at ${JSON.stringify(value)} 0)`),String(value.codePointAt(0)));
    }
    textResult('TXT-22 combining mark is a separate scalar','(text-slice "é" 1 1)','́');
    const pureText=graph('(knight join left right (return-text (text-concat left right))) '+
        '(knight exclaim text (return-text (call-text @app join text "!"))) '+
        '(knight middle text (return-text (text-slice text 1 2))) '+
        '(handler start (text-scalar-length (call-text self exclaim (call-text self middle "aλ🙂z"))))');
    passes('TXT-11 pure text composition',pureText,'3');
    const pureTextView=invoke('source',pureText); assert.equal(pureTextView.status,0,pureTextView.stderr);
    passes('TXT-12 text Weft projection',pureTextView.stdout,'3','run-weft');
    passes('TXT-13 large literal byte index',graph(`(handler start (text-byte "${'x'.repeat(300)}" 299))`),'120');
    const captureText=graph('(slot text "old") (handler start 0) '+
        '(handler change (do (set-text self text "new") (return-text "!"))) '+
        '(handler reading (return-text (text-concat (get self text) (send-text self change)))) '+
        '(handler stored (return-text (get self text)))');
    passes('TXT-17 left operand captured before right effects',captureText,'result "old!"\nresult "new"','session',
        'receive-text app reading\nreceive-text app stored\nquit\n');
    passes('TXT-18 constructed text through granted output',graph('(package tool) '+
        '(handler start (io-write output self done (text-concat "hi" "λ"))) '+
        '(handler done payload status length request 0)'),'hiλ','script');
    rejects('TXT-19 wrong text operand',calculation('(text-scalar-length (text-concat #ff "a"))'));
    rejects('TXT-20 wrong text return kind',graph('(knight number 7) (handler start (text-length (call-text self number)))'));
    for (const expression of ['(text-scalar-at "" 0)','(text-scalar-at "x" -1)','(text-scalar-at "λ" 1)',
        '(text-slice "λ" 0 2)','(text-slice "λ" 2 0)','(text-slice "λ" 0 -1)']) {
        const body=expression.startsWith('(text-scalar-at') ? expression : `(text-length ${expression})`;
        const failed=rejects('TXT-10 invalid scalar range '+expression,calculation(body));
        assert.match(failed.stderr,/sequence index out of bounds/);
    }
    const largeText='x'.repeat(1021),largeToken=JSON.stringify(largeText);
    textResult('TXT-14 full concat capacity',`(text-concat ${largeToken} "")`,largeText);
    const tooLarge=rejects('TXT-15 concat capacity failure',calculation(`(text-length (text-concat ${largeToken} "x"))`));
    assert.match(tooLarge.stderr,/sequence value capacity exceeded/);
    const escapedOverflow=rejects('TXT-23 escaped capacity failure',calculation(`(text-length (text-concat ${JSON.stringify('\n'.repeat(500))} ${JSON.stringify('\n'.repeat(11))}))`));
    assert.match(escapedOverflow.stderr,/sequence value capacity exceeded/);
    const transactionalText=graph(`(slot value 0) (slot text "old") (handler start 0) `+
        `(handler fail (do (set self value 9) (set-text self text (text-concat ${largeToken} "x")))) `+
        '(handler reading (get self value)) (handler text (return-text (get self text)))');
    passes('TXT-16 constructor failure rollback',transactionalText,'error sequence value capacity exceeded\nresult 0\nresult "old"',
        'session','send app fail\nsend app reading\nreceive-text app text\nquit\n');
    passes('VAL-01 full text token',graph(`(handler start (text-length ${largeToken}))`),'1021');
    rejects('VAL-02 text capacity overflow',graph(`(handler start (text-length "${'x'.repeat(1022)}"))`));
    const largeBytes='#'+'ff'.repeat(511);
    passes('VAL-03 full byte token',graph(`(handler start (bytes-length ${largeBytes}))`),'511');
    rejects('VAL-04 byte capacity overflow',graph(`(handler start (bytes-length ${largeBytes}ff))`));
    const stored=graph(`(slot text "") (handler start 0) (handler accept value (set-text self text value)) (handler reading (return-text (get self text)))`);
    passes('VAL-05 long message and live slot',stored,`result 1021\nresult ${largeToken}`,'session',`send-text app accept ${largeToken}\nreceive-text app reading\nquit\n`);
    passes('VAL-06 long stored bytes',graph(`(slot bytes ${largeBytes}) (handler start (bytes-at (get self bytes) 510))`),'255');
    passes('VAL-07 long Weft projection',invoke('source',graph(`(handler start (text-length ${largeToken}))`)).stdout,'1021','run-weft');
    passes('VAL-08 long text round trip',graph(`(slot text ${largeToken}) (handler start (text-length (get self text)))`),'1021','roundtrip');
    rejects('VAL-10 oversized transport remains denied',graph(`(package tool) (slot text ${largeToken}) (handler start (io-write output self done (get self text))) (handler done payload status length request 0)`),'script');
    rejects('VAL-09 names remain bounded',`(warp 1 (entry ${'a'.repeat(64)} start) (object ${'a'.repeat(64)} (handler start 0)))`);
    const argumentSource=graph('(package tool) (slot entry-selector "start") (handler start (text-length (argument 0)))');
    for (const argument of ['λ'.repeat(200),'\n'.repeat(400),largeText]) {
        const launched=invoke('script',argumentSource,undefined,['--print-result','--',argument]);
        assert.equal(launched.status,0,launched.stderr);
        assert.equal(launched.stdout.trim(),String(Buffer.byteLength(argument))); ++checks;
    }
    const unicodeName='λ-🙂.neo';
    const unicodeSource=invoke('run',pure,undefined,[],unicodeName);
    assert.equal(unicodeSource.status,0,unicodeSource.stderr); assert.equal(unicodeSource.stdout.trim(),'42'); ++checks;
    const imported=spawnSync(exe,['library','import',directory,'unicode-source',join(directory,unicodeName)],{encoding:'utf8',windowsHide:true,timeout:15000});
    assert.ifError(imported.error); assert.equal(imported.status,0,imported.stderr); ++checks;
    const unicodeOutput=join(directory,'画面-🙂.ppm');
    const preview=invoke('--manager',pure,undefined,['--clean','--preview',unicodeOutput],unicodeName);
    assert.equal(preview.status,0,preview.stderr); assert.match(readFileSync(unicodeOutput).subarray(0,30).toString(),/^P6\n/); ++checks;
    const valid=['A','é','λ','🙂','e\u0301','\u0080','\u07ff','\u0800','\ud7ff','\ue000','\uffff','\u{10000}','\u{10ffff}'];
    for (const text of valid) {
        passes('UTF-01 valid scalar '+text,graph(`(handler start (text-length "${text}"))`),String(Buffer.byteLength(text)));
    }
    passes('UTF-02 escaped controls count decoded bytes',graph('(handler start (text-length "a\\n\\t\\r\\\"\\\\"))'),'6');
    const malformed=[
        [0x80],[0xc0,0x80],[0xc1,0xbf],[0xc2],[0xe0,0x80,0x80],
        [0xed,0xa0,0x80],[0xed,0xbf,0xbf],[0xef,0xbf],
        [0xf0,0x80,0x80,0x80],[0xf4,0x90,0x80,0x80],[0xf5,0x80,0x80,0x80],[0xff],
    ];
    const textView=invoke('source',graph('(handler start (text-length "MARK"))'));
    assert.equal(textView.status,0,textView.stderr);
    passes('UTF-00 valid Weft text fixture',textView.stdout,'4','run-weft');
    const marker=textView.stdout.indexOf('"MARK"'); assert.ok(marker>=0);
    for (const [index,bytes] of malformed.entries()) {
        const value=Buffer.from(bytes);
        rejects('UTF-03 malformed Warp '+index,Buffer.concat([Buffer.from('(warp 1 (entry app start) (object app (handler start (text-length "'),value,Buffer.from('"))))')]));
        rejects('UTF-04 malformed Weft '+index,Buffer.concat([Buffer.from(textView.stdout.slice(0,marker+1)),value,Buffer.from(textView.stdout.slice(marker+5))]),'weft');
    }
    console.log(`PASS foundation conformance: ${checks} public-contract checks; full v1 gate remains open`);
} finally {
    assert.equal(dirname(resolve(directory)),temporaryRoot);
    assert.ok(directory.startsWith(join(temporaryRoot,'neo-conformance-')));
    rmSync(directory,{recursive:true,force:true});
}
