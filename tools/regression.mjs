// Make owns compilation. This driver runs checks using direct process APIs.
import assert from 'node:assert/strict';
import {spawn, spawnSync} from 'node:child_process';
import {readFileSync, writeFileSync, mkdtempSync, mkdirSync, rmSync} from 'node:fs';
import {resolve, join, dirname} from 'node:path';
import {tmpdir} from 'node:os';
import {createInterface} from 'node:readline';
import {fileURLToPath} from 'node:url';

const root = resolve(process.cwd());
const exe = resolve(process.argv[2] ?? 'build/x86_64/Windows/neo.exe');
const image = resolve(process.argv[3] ?? '../neo-image/neo-os/image.neo');
const data = JSON.parse(readFileSync(join(dirname(fileURLToPath(import.meta.url)), 'regression-data.json'), 'utf8').replace(/^\uFEFF/, ''));
const arrays = data.arrays;
const temporaryRoot = resolve(tmpdir());
const directory = mkdtempSync(join(temporaryRoot, 'neo-check-'));
const paths = {image};
for (const name of ['changed', 'invalid', 'saved', 'weft', 'lowered', 'candidate', 'effect', 'event_text', 'event_large']) {
    paths[name] = join(directory, `${name} test source`);
}
let checks = 0;
function execute(args, input) {
    const child = spawnSync(exe, args, {cwd: root, input, encoding: 'utf8', windowsHide: true,
        timeout: 60000, maxBuffer: 4 * 1024 * 1024, env: {...process.env, NEO_TEST_RENDER_READBACK: '1', NEO_AUDIO_DEVICE: 'null', NEO_TEST_PRIVATE_SELECTION: '1'}});
    assert.ifError(child.error);
    assert.equal(child.status, 0, `${args.join(' ')}\n${child.stderr}\n${child.stdout}`);
    return child.stdout.replace(/\r\n/g, '\n').trimEnd().split('\n');
}
function rejects(args, pattern) {
    const child = spawnSync(exe, args, {cwd: root, encoding: 'utf8', windowsHide: true,
        timeout: 60000, env: {...process.env, GIT_TERMINAL_PROMPT: '0'}});
    assert.ifError(child.error);
    assert.equal(child.status, 1, `${args.join(' ')} unexpectedly succeeded`);
    assert.match(child.stderr, pattern);
    assert.equal(child.stdout, '', 'Rejected launch must not publish output');
}
function expand(command) {
    return command.replace(/\$(\w+)/g, (_, name) => {
        assert.ok(paths[name], `Unknown test path ${name}`);
        return paths[name];
    });
}
function session(commands, source = paths.lowered) {
    return execute(['session', source], commands.map(expand).join('\n') + '\n');
}
function check(name, expected, source = paths.lowered) {
    const actual = session(arrays[name], source);
    assert.deepEqual(actual, typeof expected === 'string' ? arrays[expected] : expected, name);
    ++checks;
    return actual;
}
function prefix(name, expected, pattern, source = paths.lowered) {
    const actual = session(arrays[name], source);
    assert.deepEqual(actual.slice(0, -1), arrays[expected], name);
    assert.match(actual.at(-1), pattern, name);
    ++checks;
    return actual;
}
function save(name, text) { writeFileSync(paths[name], text); }

async function idleCheck() {
    const child = spawn(exe, ['session', image], {cwd: root, windowsHide: true, stdio: ['pipe', 'pipe', 'pipe']});
    let stderr = '';
    child.stderr.on('data', bytes => { stderr += bytes; });
    const lines = createInterface({input: child.stdout})[Symbol.asyncIterator]();
    let timer;
    const deadline = new Promise((_, reject) => { timer = setTimeout(() => reject(new Error(`Idle timer failed: ${stderr}`)), 5000); });
    const closed = new Promise((resolveExit, reject) => {
        child.on('error', reject);
        child.on('exit', code => code === 0 ? resolveExit() : reject(new Error(`Idle session exited ${code}: ${stderr}`)));
    });
    // A failure before awaiting closed must still have a rejection handler.
    closed.catch(() => {});
    try {
        child.stdin.write('after idle 30 instrument increment 7\n');
        for (const expected of ['queued idle', 'event idle result 7']) {
            const line = await Promise.race([lines.next(), deadline]);
            assert.equal(line.value, expected);
        }
        child.stdin.end('quit\n');
        await Promise.race([closed, deadline]);
        ++checks;
    } finally {
        clearTimeout(timer);
        child.kill();
    }
}

try {
    for (const line of execute(['selftest', image])) { console.log(line); }
    assert.deepEqual(execute(['launch-info', image, 'text-tool']), [
        'program text-tool', 'package text-tools', 'entry start', 'presentation internal', 'instances optional']);
    assert.deepEqual(execute(['program-check', image, 'text-tool']), [
        'result 5', 'result 5', 'PASS same package behavior and state in full and minimal images']);
    const minimalProgram = execute(['package', image, 'text-tool']).join('\n');
    assert.ok(minimalProgram.includes('(entry text-tool start)'));
    assert.ok(!minimalProgram.includes('(object instrument'));
    const programPath = join(directory, 'minimal-program.neo');
    writeFileSync(programPath, minimalProgram);
    assert.deepEqual(execute(['run', programPath]), ['5']);
    assert.deepEqual(session(['send-text text-tool measure "abc"', 'send text-tool reading',
        'send-text text-tool measure ""', 'send text-tool reading'], programPath),
        ['result 3', 'result 1', 'result 0', 'result 2']);
    const projectedProgram = execute(['source', programPath]).join('\n');
    const programWeftPath = join(directory, 'minimal-program.weft');
    writeFileSync(programWeftPath, projectedProgram);
    assert.deepEqual(execute(['run-weft', programWeftPath]), ['5']);
    assert.deepEqual(execute(['script', image, '--program', 'text-tool', '--print-result', '--', 'hello world']), ['11']);
    assert.deepEqual(execute(['script', image, '--program', 'text-tool', '--full', '--print-result', '--', 'abc']), ['3']);
    assert.deepEqual(execute(['script', image, '--program', 'text-tool', '--print-result']), ['5']);
    assert.deepEqual(execute(['script', image, '--program', 'text-tool', '--print-result', '--', '']), ['0']);
    assert.deepEqual(execute(['script', image, '--program', 'text-tool', '--repl', '--', 'abc'],
        'send text-tool reading\nsend text-tool start\nsend text-tool reading\nquit\n'),
        ['result 1', 'result 3', 'result 2']);
    assert.deepEqual(execute(['repl', image, '--program', 'text-tool', '--', 'abc'],
        'send text-tool reading\nsend text-tool start\nsend text-tool reading\nquit\n'),
        ['result 0', 'result 3', 'result 1']);
    assert.deepEqual(execute(['image', image, '--program', 'text-tool'],
        'send instrument reading\nsend text-tool reading\nquit\n'), ['result 0', 'result 1']);
    const echoPath = join(directory, 'echo.neo');
    writeFileSync(echoPath, minimalProgram.replace('(slot entry-selector "start")', '(slot entry-selector "echo")'));
    for (const argument of ['hello world', 'a"b\\c', '', 'line\nnext']) {
        assert.deepEqual(execute([echoPath, argument]), argument.trimEnd().split('\n'));
    }
    rejects(['script', image, '--program', 'text-tool', '--print-result', '--', 'x'.repeat(1024)], /argument exceeds current text limit/);
    rejects([echoPath], /argument index out of bounds/);
    console.log('PASS execution lifecycle: arguments, minimal/full deployment, direct scripts, byte output, and REPL on the same image instance');
    const canonicalSource = readFileSync(image, 'utf8');
    const invalidProgramPath = join(directory, 'invalid-program.neo');
    for (const [before, after, reason] of [
        ['(slot instances "optional")', '(slot presentation "host") (slot instances "optional")', null],
        ['(slot entry-selector "start")', '(slot entry-selector "missing")', /unresolved program entry/],
        ['(slot entry-selector "start")', '(slot entry-selector "measure")', /entry must take no arguments/],
        ['(slot entry-selector "start")', '(slot entry-selector 3)', /metadata must be a text name/],
        ['(slot instances "optional")', '(slot presentation "unknown")', /unknown program presentation/],
        ['(slot instances "optional")', '(slot instances "unknown")', /unknown program instance policy/],
    ]) {
        writeFileSync(invalidProgramPath, canonicalSource.replace(before, after));
        if (reason) { rejects(['launch-info', invalidProgramPath, 'text-tool'], reason); }
        else { assert.ok(execute(['launch-info', invalidProgramPath, 'text-tool']).includes('presentation host')); }
    }
    rejects(['launch-info', image, 'instrument'], /no entry-selector metadata/);
    const inertSource = canonicalSource.replace(/\(handler start\s+\(if \(= \(argument-count\) 0\)[\s\S]*?\(send self measure \(argument 0\)\)\)\)/,
        '(handler start (call self add 2147483647 1))');
    writeFileSync(invalidProgramPath, inertSource);
    const inertPackage = execute(['package', invalidProgramPath, 'text-tool']).join('\n');
    writeFileSync(programPath, inertPackage);
    rejects(['run', programPath], /integer overflow/);
    const dependencySource = canonicalSource.replace('(object instrument', '(object instrument (export reading)')
        .replace('(package text-tools)', '(package text-tools) (import external @instrument reading)');
    writeFileSync(invalidProgramPath, dependencySource);
    execute(['launch-info', invalidProgramPath, 'text-tool']);
    rejects(['package', invalidProgramPath, 'text-tool'], /invalid Warp image/);
    console.log('PASS package launch contract: inert metadata, internal default, minimal export, shared behavior, state, and Weft roundtrip');
    const dependencyProgram=join(directory,'dependency-program.neo');
    writeFileSync(dependencyProgram,'(warp 1 (entry app start) '+
        '(object app (package application) (slot entry-selector "start") (export noop) '+
        '(import sum @calculator add) (handler noop 0) (handler start (send-import sum 7))) '+
        '(object calculator (package mathematics) (export add) (import back @app noop) '+
        '(knight plus a b (+ a b)) (handler add value (call self plus value 2))) '+
        '(object unrelated (package unrelated) (handler unused 0)))');
    const dependencyExport=execute(['package',dependencyProgram,'app']).join('\n');
    assert.ok(dependencyExport.includes('(object calculator'));
    assert.ok(!dependencyExport.includes('(object unrelated'));
    writeFileSync(dependencyProgram,dependencyExport);
    rejects(['run',dependencyProgram],/package import access denied/);
    assert.deepEqual(session(['allow-import app sum','send app start'],dependencyProgram),['import allowed','result 9']);
    console.log('PASS declared dependency closure, cyclic package imports, unrelated-package exclusion, and fresh authority after export');

    const graphStore=join(directory,'graph-store'); mkdirSync(graphStore);
    const storeProgram=join(directory,'store-program.neo');
    const storeSource=operation=>'(warp 1 (entry tool start) '+
        '(object tool (package storage-tool) (slot entry-selector "start") '+
        `(handler start ${operation}) `+
        '(handler saved payload status length revision (if (= status 0) (io-write output self printed "saved"))) '+
        '(handler loaded payload status length revision (if (= status 0) (io-write output self printed payload))) '+
        '(handler printed payload status length request 0)))';
    writeFileSync(storeProgram,storeSource('(store-write documents note 0 self saved "hello")'));
    rejects(['script',storeProgram],/I\/O channel access denied/);
    rejects(['script',storeProgram,'--store','documents',graphStore,'read'],/I\/O channel access denied/);
    assert.deepEqual(execute(['script',storeProgram,'--store','documents',graphStore,'read-write']),['saved']);
    writeFileSync(storeProgram,storeSource('(store-read documents note self loaded)'));
    assert.deepEqual(execute(['script',storeProgram,'--store','documents',graphStore,'read']),['hello']);
    console.log('PASS explicit launch store grants and persistent graph data across fresh processes');
    assert.deepEqual(execute(['repl',image,'--program','text-tool','--store','documents',graphStore,'read-write'],
        'send text-tool load-input\nawait\nsend text-tool document-revision\nsend text-tool transfer-length\nsend text-tool save-input\nawait\nsend text-tool document-revision\nquit\n'),
        ['result 1','result 1','result 5','result 1','result 2']);
    console.log('PASS canonical graph text tool reads and saves through explicit storage grants');

    const checkpoints=join(directory,'checkpoints'); mkdirSync(checkpoints);
    const checkpointProgram=join(directory,'checkpoint-program.neo'); writeFileSync(checkpointProgram,minimalProgram);
    assert.deepEqual(execute(['script',checkpointProgram,'--checkpoint',checkpoints,'world','--print-result','--','abc']),['3']);
    assert.deepEqual(execute(['repl',checkpointProgram,'--resume',checkpoints,'world'],
        'send text-tool reading\nquit\n'),['result 1']);
    rejects(['script',checkpointProgram,'--checkpoint',checkpoints,'world'],/conflict/);
    rejects(['script',checkpointProgram,'--resume',checkpoints,'missing'],/eof/);
    assert.deepEqual(execute(['repl',checkpointProgram,'--resume',checkpoints,'world'],
        'send text-tool reading\nquit\n'),['result 1']);
    console.log('PASS durable graph checkpoints, explicit resume, create conflicts, and missing-world rejection');

    const library=join(directory,'image-library'), secondLibrary=join(directory,'second-library');
    mkdirSync(library); mkdirSync(secondLibrary);
    const libraryProgram=join(directory,'library-program.neo'); writeFileSync(libraryProgram,minimalProgram);
    assert.deepEqual(execute(['library','import',library,'text-tool',libraryProgram]),['revision 1']);
    assert.deepEqual(execute(['library','run',library,'text-tool']),['5']);
    assert.deepEqual(execute(['library','list',library,secondLibrary]),[`${library}\ttext-tool\timage\t1`]);
    rejects(['library','import',library,'text-tool',libraryProgram],/conflict/);
    rejects(['library','replace',library,'text-tool','0',libraryProgram],/conflict/);
    assert.deepEqual(execute(['library','replace',library,'text-tool','1',libraryProgram]),['revision 2']);
    assert.ok(execute(['library','show',library,'text-tool']).join('\n').startsWith('revision 2\n(warp 1'));
    writeFileSync(invalidProgramPath,'(warp 1 (entry missing start))');
    rejects(['library','import',library,'invalid',invalidProgramPath],/invalid/);
    rejects(['library','import',library,'../escape',libraryProgram],/invalid/);
    console.log('PASS inert image library import/list/show, multiple roots, conditional replacement, malformed data and path denial, and shared launch lifecycle');
    const discovery=join(directory,'source-discovery'); mkdirSync(discovery);
    writeFileSync(join(discovery,'a.neo'),minimalProgram);
    writeFileSync(join(discovery,'b.neo'),inertPackage);
    writeFileSync(join(discovery,'c.neo'),'invalid');
    writeFileSync(join(discovery,'d.neo'),Buffer.from([0,1,2]));
    writeFileSync(join(discovery,'ignored.txt'),minimalProgram); mkdirSync(join(discovery,'directory.neo'));
    assert.deepEqual(execute(['library','scan',discovery]),['a.neo\timage','b.neo\timage','c.neo\tinvalid','d.neo\tinvalid'].map(line=>discovery+'\t'+line));
    assert.deepEqual(execute(['library','scan',discovery]),execute(['library','scan',discovery]),'Directory scans must be repeatable');
    const crowded=join(directory,'crowded'); mkdirSync(crowded);
    for (let index=0;index<129;++index) writeFileSync(join(crowded,index+'.txt'),'');
    rejects(['library','scan',crowded],/truncated/);
    console.log('PASS inert sorted loose-image discovery, malformed/binary rejection, directory exclusion and explicit enumeration bounds');
    const settings=join(directory,'launcher-settings'); mkdirSync(settings);
    const launcher=(...args)=>execute(['launcher','--config',settings,...args]);
    assert.ok(launcher('show').includes('active-profile Default'));
    assert.deepEqual(launcher('set','theme','dark'),['revision 1']);
    launcher('set','transparency','off'); launcher('root',library); launcher('register',libraryProgram);
    launcher('profile','add','Test profile'); launcher('profile','select','Test profile');
    launcher('profile','set','Test profile','mode','minimal');
    assert.deepEqual(launcher('run','Test profile',libraryProgram),['5']);
    const persisted=launcher('show');
    assert.ok(persisted.includes('appearance dark') && persisted.includes('transparency off'));
    assert.ok(persisted.includes(`root ${library}`) && persisted.includes(`registered ${libraryProgram}`));
    assert.ok(persisted.includes('active-profile Test profile') && persisted.includes('profile Test profile minimal image-entry'));
    launcher('profile','args','Test profile','a"b\\c');
    const plan=JSON.parse(launcher('plan','Test profile',libraryProgram).join('\n'));
    assert.equal(plan.format,'neo.launch-plan/1');
    assert.deepEqual(plan.argv,['neo','script',libraryProgram,'--print-result','--','a"b\\c']);
    assert.deepEqual(execute(plan.argv.slice(1)),launcher('run','Test profile',libraryProgram));
    launcher('profile','grant','Test profile','documents',graphStore,'read');
    const grantPlan=JSON.parse(launcher('plan','Test profile',libraryProgram).join('\n'));
    assert.ok(grantPlan.argv.includes(graphStore) && grantPlan.argv.includes('--store'));
    writeFileSync(storeProgram,storeSource('(store-read documents note self loaded)'));
    assert.ok(launcher('run','Test profile',storeProgram).includes('hello'));
    rejects(['launcher','--config',settings,'root','relative-path'],/invalid|io-error/);
    const beforePreview=launcher('show');
    execute(['--manager','--config',settings,'--clean','--preview',join(directory,'launcher-preview.ppm'),'--theme','light']);
    assert.deepEqual(launcher('show'),beforePreview,'Headless previews must not alter persistent user settings');
    const previewBefore=join(directory,'view-before.ppm'),previewAfter=join(directory,'view-after.ppm');
    execute(['--manager','--clean','--view','settings','--preview',previewBefore,libraryProgram]);
    execute(['--manager',libraryProgram,'--clean','--view','settings','--preview',previewAfter]);
    assert.deepEqual(readFileSync(previewBefore),readFileSync(previewAfter),'Explicit view must survive opening a source later in argv');
    const userPolicy=join(directory,'user-policy'); mkdirSync(userPolicy);
    const policy=spawnSync(exe,['launcher','show'],{cwd:root,encoding:'utf8',windowsHide:true,
        env:{...process.env,LOCALAPPDATA:userPolicy,XDG_CONFIG_HOME:userPolicy}});
    assert.ifError(policy.error); assert.equal(policy.status,0,policy.stderr);
    assert.match(policy.stdout,/settings .*neo/);
    const malformed=join(directory,'malformed-settings'); mkdirSync(malformed);
    writeFileSync(storeProgram,storeSource('(store-write documents launcher-settings 0 self saved "invalid")'));
    assert.deepEqual(execute(['script',storeProgram,'--store','documents',malformed,'read-write']),['saved']);
    rejects(['launcher','--config',malformed,'set','theme','light'],/invalid/);
    writeFileSync(storeProgram,storeSource('(store-read documents launcher-settings self loaded)'));
    assert.deepEqual(execute(['script',storeProgram,'--store','documents',malformed,'read']),['invalid']);
    console.log('PASS launcher restart persistence, named profiles, shared minimal launch, roots, registration and clean preview isolation');
    const store = join(directory, 'exercise-store');
    mkdirSync(store);
    const exerciseArgs = ['exercise-test', image, 'lifecycle-exercise', store];
    for (const [initial, saved] of [[0, 5], [5, 10]]) {
        const result = execute(exerciseArgs).join('\n');
        assert.match(result, new RegExp(`PASS exercise: restored ${initial} saved ${saved};`));
        console.log(result);
    }
    // A separate process restores the stored graph, with no serialized grants.
    const checkpoint = join(directory, 'checkpoint.neo');
    // Ask the broker for portable Warp instead of interpreting private headers.
    const graphSnapshot = execute(['exercise-snapshot', store]).join('\n');
    writeFileSync(checkpoint, graphSnapshot);
    assert.deepEqual(session(['send lifecycle-exercise reading', 'send lifecycle-exercise restore'], checkpoint),
        ['result 10', 'error document access denied']);
    const platform = execute(['platform']);
    assert.match(platform[0], /word-bits 64 processors [1-9][0-9]* page-bytes [1-9][0-9]* clock-resolution-ns [1-9]/);
    assert.match(platform[1], /input [01] surfaces [01] storage 1 network-loopback 1 entropy 1 native-isolation 1/);
    assert.deepEqual(execute(['session', image], 'send instrument reading'), ['result 0']);
    assert.deepEqual(execute(['session', image], 'x'.repeat(70000) + '\nrevision\nquit\n'),
        ['error command exceeds limit', 'revision 1']);
    assert.deepEqual(execute(['run', image]), ['42']);
    assert.deepEqual(execute(['roundtrip', image]), ['42']);
    const initial = execute(['snapshot', image]).join('\n');
    assert.match(initial, /\(slot level 42\)/);
    assert.match(initial, /\(slot level 7\)/);
    const cloned = prefix('clones', 'clone_expected', /\(object first-copy \(delegate @instrument\).*\(slot level 8\)\)/, image);
    save('saved', cloned.at(-1));
    check('restored_clone', ['result 8', 'result 5'], paths.saved);
    check('deletion', 'deletion_expected', paths.saved);
    save('weft', data.fixture);
    const lowered = execute(['weft', paths.weft]).join('\n');
    save('lowered', lowered);
    assert.deepEqual(execute(['run-weft', paths.weft]), ['42']);

    const events = session(arrays.events, image);
    assert.deepEqual(events.filter(line => line.startsWith('event ')), arrays.event_expected);
    assert.ok(events.includes('cancelled cancelled') && events.includes('result 10'));
    await idleCheck();
    save('event_text', 'hello world'); save('event_large', 'x'.repeat(80));
    const fileCommands = arrays.file_events.map((line, index) => line.replace('{0}', index === 0 ? paths.event_text : paths.event_large));
    const files = session(fileCommands);
    assert.deepEqual(files.filter(line => line.startsWith('event ')), arrays.file_expected);
    assert.equal(files.filter(line => line === 'result "hello world"').length, 2);
    check('graph_events', [...arrays.graph_expected, ...Array.from({length: 8}, (_, i) => `event image-${i+3} result 100`), 'result 100']);
    check('inherited_events', 'inherited_expected', image);
    const full = session([
        ...Array.from({length: 31}, (_, i) => `after held-${i+1} 60000 meter reading`),
        'trace workspace queue-many 2', 'send meter reading',
        ...Array.from({length: 31}, (_, i) => `cancel held-${i+1}`), 'await', 'send meter reading', 'quit']);
    assert.ok(full.includes('error event queue full'));
    assert.equal(full.filter(line => line === 'result 0').length, 2);
    assert.ok(!full.some(line => line.startsWith('event ') || line.includes('committed')));
    save('candidate', lowered.replace('(call self sum value 7)', '(call self sum value 9)'));
    const acceptance = prefix('acceptance', 'acceptance_expected', /\(slot total 37\)/);
    save('saved', acceptance.at(-1));
    check('reopened', 'reopened_expected', paths.saved);
    check('package_calls', 'package_expected');
    save('saved', lowered.replace('(import calculate @package-service add)', '(import calculate @package-service-other add)').trimEnd().slice(0, -1) +
        ' (object package-service-other (package arithmetic-service) (export add) (handler add value 99)))');
    check('retarget_calls', ['import allowed', 'revision 2', 'error package import access denied']);

    for (const [name, expected] of [
        ['lifecycle','lifecycle_expected'], ['fractions','fraction_expected'], ['float_vector','float_vector_expected'],
        ['floating_returns','floating_expected'], ['constructed','construction_expected'], ['ref_results','ref_returns'],
        ['vector_results','vector_returns'], ['byte_results','byte_expected'], ['text_input','input_expected'],
        ['text_copy','copy_expected'], ['text_result','result_expected']]) { check(name, expected); }
    check('locals', ['result 3.125', 'revision 1 receiver meter owner meter target slot caption', '    slot caption = "changed";']);
    check('dispatch', ['result 5', 'result 1', 'error runtime receiver does not implement the message']);
    for (const [name, expected, pattern] of [
        ['live_floats','live_float_expected', /\(slot fractional-coordinates ~\[4\.5, -6\.25\]\)/],
        ['float_slot','float_expected', /\(slot fraction ~3\.125\)/],
        ['refs','refs_expected', /\(slot selected @math\)/],
        ['vector_slot','vector_expected', /\(slot copied-coordinates \[7, -2, 15\]\)/],
        ['binary_slot','binary_expected', /\(slot copied-packet #00ff\)/],
        ['text_writes','text_expected', /\(slot caption ""\)/]]) { prefix(name, expected, pattern); }

    const projected = execute(['source', image]).join('\n');
    assert.match(projected, /if \(input < 0\) then return 0/);
    assert.match(projected, /left \* right/);
    save('weft', projected);
    assert.deepEqual(execute(['run-weft', paths.weft]), ['42']);
    save('weft', projected.replace('handler reading() = get self.level;', 'handler reading() = call @arithmetic.double(get self.level);'));
    const live = session(arrays.live_weft, image);
    assert.deepEqual(live.slice(0, 4), arrays.live_expected);
    assert.match(live.join('\n'), /handler reading\(\) = call @arithmetic.double/);
    const changed = readFileSync(image, 'utf8').replace('(handler reading (get self level))', data.changedHandlers)
        .replace('(slot level 0)', '(slot extra 5) (slot level 100)');
    save('changed', changed);
    save('invalid', changed.replace('(send @instrument sample 21)', '(send @instrument sample)'));
    const response = prefix('commands', 'expected', /\(slot extra 5\) \(slot level 42\)/, image);
    assert.match(response.at(-1), /\(slot level 7\)/);
    for (const [name, expected] of [['arguments','argument_results'], ['multi','multi_expected'], ['trace','trace_expected'], ['evaluation','evaluation_expected']]) {
        check(name, expected, image);
    }
    const loop = session(arrays.loop, image);
    assert.deepEqual(loop.slice(0, 9), arrays.loop_start);
    assert.deepEqual(loop.slice(-4), arrays.loop_end);
    const inspection = session(arrays.inspection, image).join('\n');
    for (const pattern of [/target knight double\n\(knight double value/, /target knight double\n    knight double\(value\)/,
        /receiver instrument owner instrument-prototype target handler sample\n    handler sample/,
        /result 0\nresult 42\nrevision 2/, /target slot level\n\(slot level 100\)/,
        /target slot level\n    slot level = 42;\nerror unknown inspection member/]) { assert.match(inspection, pattern); }
    const view = session(arrays.knight_view, image).join('\n');
    assert.match(view, /target knight double\n    knight double\(value\)/);
    assert.match(view, /transition increment\(state, amount\) -> \{ nextState, result \}/);
    assert.match(view, /target handler export\nunresolved: document I\/O\nresult 0$/);
    const transformed = session(arrays.transformed, image);
    assert.equal(transformed.length, 5);
    assert.match(transformed[0], /^\(let factor 3 /);
    assert.deepEqual(transformed.slice(1,3), ['error no matching atom in Knight body', 'error stale graph revision']);
    assert.match(transformed[4], /\(let factor 2 /);
    save('candidate', transformed[0]); save('effect', '(write-document value)');
    const probe = [...arrays.probe];
    probe[1] = `probe 1 arithmetic double as knight "${paths.candidate}" 21`;
    probe[2] = `probe 1 arithmetic double as knight "${paths.effect}" 21`;
    assert.deepEqual(session(probe, image), arrays.probe_expected);
    let publishIndex = 0;
    const publication = arrays.publication.map(line => line.includes('{0}') ?
        line.replace('{0}', publishIndex++ === 0 ? paths.effect : paths.candidate) : line);
    assert.deepEqual(session(publication, image), arrays.publication_expected);
    const lattice = session(arrays.lattice, image);
    assert.equal(lattice.length, 16);
    assert.deepEqual(lattice.slice(0,5), ['placed instrument','projection revision 1 x y','instrument 2 3','projection revision 1 z t','instrument 5 7']);
    for (const index of [5,7,11]) { assert.equal(lattice[index], 'revision 1 receiver instrument owner instrument target object instrument'); }
    assert.equal(lattice[6], lattice[8]); assert.equal(lattice[6], lattice[12]);
    assert.equal(lattice[10], 'error ambiguous projected point');
    assert.deepEqual(lattice.slice(13), ['revision 1','revision 2','error no node at projected point']);
    save('saved', response.at(-1));
    check('restored', ['result 84'], paths.saved);
    console.log(`PASS Make regression driver: ${checks} session checks plus native, event, source-view, and persistence gates`);
} finally {
    // Delete only the uniquely created test directory directly under the temp root.
    assert.equal(dirname(resolve(directory)), temporaryRoot);
    assert.ok(directory.startsWith(join(temporaryRoot, 'neo-check-')));
    rmSync(directory, {recursive: true, force: true});
}
