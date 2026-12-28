#!/usr/bin/env node
/* Uses mstlink's web page in a headless Chrome, with a program running in
 * build/mst. Needs node 22 and Chrome or Chromium; skipped without them.
 *
 *     tests/test_page.mjs [folder for screenshots] */
import {spawn, spawnSync} from 'node:child_process';
import fs from 'node:fs';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';

const root = path.resolve(import.meta.dirname, '..'), shots = process.argv[2];
const chrome = ['google-chrome', 'chromium', 'chromium-browser'].find(c => spawnSync('which', [c]).status === 0);
if (!chrome || typeof WebSocket === 'undefined') { console.log('page: skipped, it needs Chrome and node 22'); process.exit(0); }
const sleep = ms => new Promise(r => setTimeout(r, ms));
const free = () => new Promise(r => { const s = net.createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); }); });
const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'mst-page-')), code = path.join(folder, 'code');
const children = [];
const start = (cmd, args, stdio) => { const c = spawn(cmd, args, {cwd: folder, stdio}); children.push(c); return c; };
let failures = 0, checks = 0;

fs.mkdirSync(code);
fs.writeFileSync(path.join(code, 'Motor.st'), `Object subclass: #Motor
    instanceVariableNames: 'speed log'!

!Motor methodsFor: 'running'!
speed: n
    speed := n!

ramp: n
    | step |
    step := n // 4.
    1 to: 4 do: [:i | self speed: i * step].
    ^speed!

safely: aBlock
    ^aBlock ensure: [self speed: 0]! !

!Motor methodsFor: 'broken'!
start: n
    | half |
    half := n / (1 - (n bitAnd: 1)).
    half zork.
    ^self ramp: half! !
`);
fs.writeFileSync(path.join(code, 'Main.st'), `Object subclass: #Main!
Smalltalk at: #M put: nil!
!Main class methodsFor: 'startup'!
start
    M := Motor new.
    [true] whileTrue: [Smalltalk wait: 50]! !
`);

let ws, id = 0, typed = ''; /* what to answer when the page asks for a name */
const asked = [];
const waiting = new Map(), problems = [];
function cdp(method, params = {}) { return new Promise((ok, no) => { waiting.set(++id, {ok, no}); ws.send(JSON.stringify({id, method, params})); }); }
async function js(expression) {
  const r = await cdp('Runtime.evaluate', {expression, awaitPromise: true, returnByValue: true});
  if (r.exceptionDetails) throw new Error(expression + ': ' + (r.exceptionDetails.exception?.description ?? r.exceptionDetails.text));
  return r.result.value;
}
async function until(expression, what = expression) {
  checks++;
  const begun = Date.now();
  for (const end = begun + 8000; Date.now() < end; await sleep(40)) if (await js(expression)) { if (process.env.TIMES) console.log(Date.now() - begun, what); return true; }
  failures++;
  console.log(`FAIL ${what}\n     why: ${await js(`document.getElementById('why').textContent + ' / ' + [...document.querySelectorAll('.message')].map(e => e.textContent).join(' / ') + ' / ' + document.getElementById('frames').textContent + ' / asked: ' + ${JSON.stringify(asked.at(-1) ?? '')}`)}`);
  return false;
}
const click = name => js(`document.getElementById('${name}').click()`);
const choose = (list, text) => js(`{ const li = [...document.querySelectorAll('#${list} li, #${list} tr')].find(e => e.textContent.trim().startsWith(${JSON.stringify(text)})); if (!li) throw new Error('no ${list} entry ${text}'); li.click(); }`);
const has = (name, text) => `document.getElementById('${name}').textContent.includes(${JSON.stringify(text)})`;
const type = (name, text) => js(`{ const a = document.getElementById('${name}'); a.value = ${JSON.stringify(text)}; a.dispatchEvent(new Event('input')); a.setSelectionRange(0, a.value.length); }`);
const marked = text => `document.querySelector('#frame-code mark')?.parentElement.textContent && [...document.querySelectorAll('#frame-code mark')].map(e => e.textContent).join('') === ${JSON.stringify(text)}`;
async function shot(name) {
  if (!shots) return;
  const r = await cdp('Page.captureScreenshot', {format: 'png'});
  fs.writeFileSync(path.join(shots, name + '.png'), Buffer.from(r.data, 'base64'));
}

try {
  const [port, web, web2, debugPort] = [await free(), await free(), await free(), await free()];
  spawnSync(path.join(root, 'build/mstc'), ['-b', path.join(root, 'build/base.img'), '-o', 'app.img', 'code/Motor.st', 'code/Main.st'], {cwd: folder});
  start(path.join(root, 'build/mst'), ['-l', String(port), 'app.img'], ['pipe', 'ignore', 'inherit']);
  await sleep(200);
  start(path.join(root, 'build/mstlink'), ['-d', `localhost:${port}`, '-w', String(web), 'code'], ['pipe', 'ignore', 'inherit']);
  /* A project of two devices, neither of them connected */
  for (const [file, text] of [['shared/Wheel.st', 'Object subclass: #Wheel!\n!Wheel methodsFor: \'x\'!\nturn\n    ^1! !\n'], ['robot/a/device.txt', 'name = Robot front\nuses = ../../shared'], ['robot/a/Lamp.st', 'Object subclass: #Lamp!\n'], ['robot/b/device.txt', 'name = Robot back\nuses = ../../shared'], ['robot/b/Horn.st', 'Object subclass: #Horn!\n']]) {
    fs.mkdirSync(path.dirname(path.join(folder, file)), {recursive: true});
    fs.writeFileSync(path.join(folder, file), text);
  }
  start(path.join(root, 'build/mstlink'), ['-d', 'localhost:1', '-l', 'other.st', '-w', String(web2), 'robot'], ['pipe', 'ignore', 'inherit']);
  /* Updating itself, Chrome drops its connections, and requests fail. */
  start(chrome, ['--headless=new', '--disable-gpu', '--no-first-run', '--disable-component-update', '--disable-background-networking', `--remote-debugging-port=${debugPort}`, `--user-data-dir=${folder}/chrome`, '--window-size=1280,860', 'about:blank'], 'ignore');
  let page;
  for (let i = 0; i < 100 && !page; i++) {
    await sleep(100);
    page = await fetch(`http://127.0.0.1:${debugPort}/json`).then(r => r.json()).then(l => l.find(p => p.type === 'page')).catch(() => null);
  }
  ws = new WebSocket(page.webSocketDebuggerUrl);
  await new Promise(r => { ws.onopen = r; });
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id) { const w = waiting.get(m.id); waiting.delete(m.id); m.error ? w.no(new Error(m.error.message)) : w.ok(m.result); }
    if (m.method === 'Runtime.exceptionThrown') problems.push(m.params.exceptionDetails.exception?.description ?? m.params.exceptionDetails.text);
    if (m.method === 'Page.javascriptDialogOpening') { asked.push(m.params.message); cdp('Page.handleJavaScriptDialog', {accept: true, promptText: typed}); }
  };
  await cdp('Runtime.enable');
  await cdp('Page.enable');
  await cdp('Page.navigate', {url: `http://localhost:${web}/`});

  /* Browsing */
  await until(`/^Connected to Linux on localhost:[0-9]+$/.test(document.getElementById('board')?.textContent)`, 'says what it is connected to');
  await until(`document.getElementById('board').title.includes('Micro Smalltalk 0.')`, 'and the version');
  await until(has('classes', 'Motor'));
  await choose('classes', 'Motor');
  await until(has('categories', 'broken'));
  await choose('selectors', 'ramp:');
  await until(`document.getElementById('code-text').value.startsWith('ramp: n')`);
  await until(`document.getElementById('category').value === 'running'`);
  await shot('browser');
  await click('senders');
  await until(has('selectors', 'Motor>>start:'), 'senders');
  await click('implementors');
  await choose('selectors', 'Motor>>ramp:');

  /* A method written in C has a description, and cannot be replaced by that */
  await choose('classes', 'Semaphore');
  await choose('selectors', 'wait');
  await until(`document.getElementById('code-text').value.startsWith('wait') && document.getElementById('code-text').value.endsWith('<primitive>')`, 'a description');
  await shot('primitive');
  await click('accept');
  await until(`document.getElementById('code-message').textContent.length > 10`, 'it does not compile');
  await choose('classes', 'Motor');
  await choose('selectors', 'ramp:');

  /* The comment of a class is above its definition */
  await choose('classes', 'SPI');
  await until(`/^Object subclass: #SPI[^"]*'\\n\\n"A device on an SPI bus[^"]*isSelected[^"]*"$/.test(document.getElementById('code-text').value)`, 'a class comment');
  await shot('class-comment');
  await choose('classes', 'Motor');
  await choose('selectors', 'ramp:');

  /* Changing a method, with a mistake first */
  await type('code-text', 'ramp: n\n    ^zork');
  await click('accept');
  await until(has('code-message', 'undeclared variable zork'));
  await type('code-text', 'ramp: n\n    "Steps!"\n    | step |\n    step := n // 4.\n    1 to: 4 do: [:i | self speed: i * step].\n    ^speed');
  await click('accept');
  await until(has('code-message', 'changed Motor>>ramp:'));
  checks++;
  if (!fs.readFileSync(path.join(code, 'Motor.st'), 'utf8').includes('"Steps!!"')) { failures++; console.log('FAIL the file has the change'); }

  /* The workspace */
  await type('workspace-text', '3 + 4');
  await click('print-it');
  await until(`document.getElementById('workspace-text').value === '3 + 4 7'`, 'print it');

  /* Something endless, and the transcript */
  await type('workspace-text', "[Smalltalk wait: 20] repeat");
  await click('do-it');
  await js(`document.getElementById('transcript').textContent = 'tick '.repeat(2000)`); /* this VM prints elsewhere */
  await click('expand');
  await until(`document.querySelector('main').firstElementChild.id === 'transcript-pane' && document.getElementById('browser').offsetWidth === 0 && document.getElementById('transcript').offsetWidth > 700`, 'expanded');
  await until(`!document.getElementById('stop-it').disabled`, 'stop can be used');
  await until(has('workspace-message', 'still running'));
  await shot('transcript');
  await click('stop-it');
  await until(`document.getElementById('stop-it').disabled && document.getElementById('workspace-message').hidden`, 'stopped');
  await click('clear');
  await until(`document.getElementById('transcript').textContent === ''`, 'cleared');
  await click('expand');
  await until(`document.getElementById('browser').offsetWidth > 700 && document.getElementById('side').lastElementChild.id === 'transcript-pane'`, 'shrunk');
  await type('workspace-text', '5 + 4');
  await click('print-it');
  await until(`document.getElementById('workspace-text').value === '5 + 4 9'`, 'the workspace is free again');
  await type('workspace-text', '[true] whileTrue');
  await click('do-it');
  await until(`!document.getElementById('stop-it').disabled`, 'a loop that never waits');
  await click('stop-it');
  await until(`document.getElementById('stop-it').disabled`, 'stopped as well');

  /* An error in a process opens the debugger. */
  await type('workspace-text', "p := [M safely: [M start: 9]] newProcess. p name: 'job'; resume");
  await click('do-it');
  await until(`!document.getElementById('debugger').hidden`, 'the debugger opens');
  await until(has('why', 'division by zero'));
  await until(marked('half := n / (1 - (n bitAnd: 1))'), 'the statement is marked');
  await until(has('variables', 'nil'));
  await type('frame-eval', 'n + 1');
  await click('frame-eval-go');
  await until(has('frame-message', '10'), 'evaluate in a frame');
  await choose('variables', 'self');
  await until(has('parts', 'speed'), 'inspector');
  await shot('error');

  /* Fix it, twice, and go on step by step. */
  await type('frame-code-text', 'start: n\n    | half |\n    half := n // 2.\n    half zork.\n    ^self ramp: half');
  await click('frame-accept');
  await until(marked('half := n // 2'), 'restarted');
  await click('over');
  await until(marked('half zork'));
  await until(has('variables', 'half4'), 'the variable has its value');
  await click('over');
  await until(has('why', '#zork'));
  await type('frame-code-text', 'start: n\n    | half |\n    half := n // 2.\n    ^self ramp: half');
  await click('frame-accept');
  await until(marked('half := n // 2'));
  await click('over');
  await until(marked('^self ramp: half'));
  await click('into');
  await until(marked('step := n // 4'));
  await until(has('frames', 'Motor>>ramp:'));
  await click('over');
  await click('over');
  await until(marked('self speed: i * step'), 'in the loop');
  await until(has('variables', 'step1'));
  await choose('variables', 'self');
  await click('over');
  await until(has('parts', 'speed1'), 'the inspector follows');
  await shot('stepping');
  await click('out');
  await until(marked('^self ramp: half'), 'stepped out');
  await click('resume');
  await until(has('why', 'has ended'));
  await type('workspace-text', 'M speed: 0; ramp: 8');
  await click('print-it');
  await until(`document.getElementById('workspace-text').value.endsWith(' 8')`, 'the fixed code');

  /* A new class, a new method, another category, and away again */
  await click('tab-browser');
  await click('new-class');
  await type('code-text', "Object subclass: #Pump instanceVariableNames: 'rate'");
  await click('accept');
  await until(has('classes', 'Pump'));
  await until(has('code-message', 'added class Pump'));
  await click('new-method');
  await type('code-text', 'rate\n    ^rate');
  await js(`document.getElementById('category').value = 'accessing'`);
  await click('accept');
  await until(has('code-message', 'added Pump>>rate'));
  await js(`document.getElementById('category').value = 'private'`);
  await click('accept');
  await until(has('categories', 'private'));
  checks++;
  const pump = fs.readFileSync(path.join(code, 'Pump.st'), 'utf8');
  if (pump !== "Object subclass: #Pump instanceVariableNames: 'rate'!\n\n!Pump methodsFor: 'private'!\nrate\n    ^rate! !\n") { failures++; console.log('FAIL Pump.st\n' + pump); }
  await click('remove');
  await until(has('code-message', 'removed Pump>>rate'));

  /* Files on the board */
  const evaluated = async (text, want, what) => { await type('workspace-text', text); await click('print-it'); await until(`document.getElementById('workspace-text').value.endsWith(${JSON.stringify(' ' + want)})`, what); };
  const file = text => `document.getElementById('file-text').value === ${JSON.stringify(text)}`;
  await click('tab-files');
  await until(has('file-list', 'There are no files.'));
  await until(`document.getElementById('file-text').readOnly && document.getElementById('file-save').disabled && !document.getElementById('file-new').disabled`, 'nothing is open');
  typed = 'config.json';
  await click('file-new');
  await until(has('file-name', 'config.json, not saved yet'));
  await type('file-text', '{\n    "name": "é", "speed": 40\n    "id": 3\n}\n');
  await click('file-save');
  await until(has('file-message', 'line 3, column 5: expected , or }'), 'a mistake is not saved');
  await until(`document.activeElement.id === 'file-text' && document.activeElement.selectionStart === 35`, 'and the cursor is there');
  await shot('file-mistake');
  await evaluated('File names size', '0', 'the board has nothing yet');
  const good = '{\n    "name": "é", "speed": 40,\n    "id": 3\n}\n';
  await type('file-text', good);
  await click('file-save');
  await until(`${has('file-message', 'Saved.')} && ${has('file-list', 'config.json')} && document.getElementById('file-name').textContent === 'config.json'`, 'saved');
  await shot('files');
  await evaluated("(Json read: (File named: 'config.json') contents) at: 'speed'", '40', 'the program can read it');
  await type('file-text', 'something else');
  await click('file-cancel');
  await until(file(good), 'cancel');
  /* The program changes it as well */
  await evaluated("(File named: 'config.json') contents: '[1]'. 7", '7', 'the program saves the file');
  await type('file-text', '[2]');
  await click('file-save');
  await until(has('file-message', 'Saved.'));
  checks++;
  if (!asked.at(-1).includes('has changed on the board')) { failures++; console.log('FAIL it did not ask: ' + asked.at(-1)); }
  await click('file-restart');
  await until(has('file-message', 'cannot be restarted from here'), 'no restart on Linux');
  typed = 'other.json';
  await click('file-rename');
  await until(`${has('file-name', 'other.json')} && ${has('file-list', 'other.json')} && !${has('file-list', 'config.json')}`, 'renamed');
  await evaluated("(File named: 'other.json') contents size", '3', 'with its contents');
  /* From this computer and back, bytes that are no text too */
  const upload = async (name, contents) => {
    fs.writeFileSync(path.join(folder, name), contents);
    const {root: top} = await cdp('DOM.getDocument'), {nodeId} = await cdp('DOM.querySelector', {nodeId: top.nodeId, selector: '#file-chosen'});
    await cdp('DOM.setFileInputFiles', {nodeId, files: [path.join(folder, name)]});
  };
  const wild = Buffer.from([...Array(3000).keys()].map(i => i * 7 % 256));
  await upload('wild.bin', wild);
  await until(`${has('file-name', 'wild.bin')} && ${has('file-message', 'not plain text')} && document.getElementById('file-text').readOnly`, 'uploaded');
  await upload('bad.json', '{"a" 1}');
  await until(has('file-message', 'bad.json is not proper JSON: line 1, column 6'), 'a mistake is not uploaded either');
  const downloads = path.join(folder, 'downloads');
  await cdp('Browser.setDownloadBehavior', {behavior: 'allow', downloadPath: downloads});
  await click('file-download');
  checks++;
  let back = null;
  for (let i = 0; i < 100 && back?.length !== wild.length; i++) { await sleep(50); try { back = fs.readFileSync(path.join(downloads, 'wild.bin')); } catch { /* not yet */ } }
  if (!back?.equals(wild)) { failures++; console.log('FAIL the download differs: ' + back?.length); }
  await click('file-remove');
  await until(`!${has('file-list', 'wild.bin')} && ${has('file-list', 'other.json')} && document.getElementById('file-name').textContent === ''`, 'deleted');
  await evaluated("(File named: 'new.txt') contents: 'x'. 8", '8', 'a file of the program');
  await until(has('file-list', 'new.txt1 byte'), 'the list follows');

  /* When the page goes, so does the debugger. */
  await type('workspace-text', "p := [[M zork] ensure: [M speed: 77]] newProcess. p name: 'last'; resume");
  await click('do-it');
  await until(`${has('why', '#zork')} && ${has('who', 'last')}`);
  await cdp('Emulation.setDeviceMetricsOverride', {width: 400, height: 800, deviceScaleFactor: 1, mobile: true});
  await until('document.documentElement.scrollWidth <= 400', 'it fits a phone');
  await shot('narrow');
  await cdp('Emulation.clearDeviceMetricsOverride');
  await cdp('Page.navigate', {url: 'about:blank'});
  await sleep(500);
  const other = await fetch(`http://localhost:${web}/link/P`, {method: 'POST', body: '0\0'}).then(r => r.text());
  checks++;
  if (!/last\0\d+\0failed/.test(other)) { failures++; console.log('FAIL the process was let go: ' + JSON.stringify(other)); }

  /* Devices: always the code of just one */
  await cdp('Page.navigate', {url: `http://localhost:${web2}/`});
  await until(`document.getElementById('device')?.selectedOptions[0]?.textContent === 'Robot front' && document.title.startsWith('Robot front')`, 'the first device');
  await until(`${has('classes', 'Lamp')} && ${has('classes', 'Shared: shared')} && !${has('classes', 'Horn')}`, 'its classes');
  await until(has('board', 'Robot front is not connected'), 'why there is no connection');
  await choose('classes', 'Wheel');
  await until(has('where', 'also used by Robot back: '), 'who else uses it');
  await shot('device');
  const pick = name => js(`{ const d = document.getElementById('device'); d.value = [...d.options].find(o => o.textContent === '${name}').value; d.dispatchEvent(new Event('change')); }`);
  await pick('Robot back');
  await until(`${has('classes', 'Horn')} && !${has('classes', 'Lamp')} && document.title.startsWith('Robot back')`, 'the other device');
  await until(`${has('where', 'also used by Robot front: ')} && document.getElementById('code-text').value.includes('Wheel')`, 'still at the shared class');
  await until(has('board', 'Robot back is not connected'), 'the board follows');
  await until(`document.getElementById('folder').hidden`, 'no choice of folders');
  await click('new-class');
  await until(`!document.getElementById('folder').hidden && document.getElementById('folder').selectedOptions[0].textContent === 'Robot back'`, 'a new class is for this device');
  await js(`document.getElementById('folder').selectedIndex = 1`);
  await type('code-text', "Object subclass: #Axle instanceVariableNames: ''");
  await shot('new-class');
  await click('accept');
  await until(`${has('classes', 'Axle')} && ${has('where', 'also used by Robot front')}`, 'or a shared one');
  checks++;
  if (!fs.existsSync(path.join(folder, 'shared/Axle.st'))) { failures++; console.log('FAIL Axle.st is not in the shared folder'); }
} catch (e) {
  failures++;
  console.log('FAIL ' + e.stack);
} finally {
  for (const c of children) c.kill('SIGKILL');
  await sleep(300);
  fs.rmSync(folder, {recursive: true, force: true, maxRetries: 5});
}
for (const p of problems) { failures++; console.log('FAIL error in the page: ' + p); }
console.log(`page: ${checks} checks, ${failures} failures`);
process.exit(failures ? 1 : 0);
