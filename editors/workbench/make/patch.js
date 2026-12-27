// Applies a patch of `git diff` to a folder, without git:
//
//     node patch.js FOLDER PATCH
//
// Each line has to be where the patch expects it. The base is frozen, so a line that has moved is a mistake.
'use strict';
const fs = require('fs'), path = require('path');
const [folder, patch] = process.argv.slice(2);
let count = 0;
for (const part of fs.readFileSync(patch, 'utf8').split(/^diff --git .*\n/m).slice(1)) {
	const lines = part.split('\n'), name = /^\+\+\+ b\/(.*)$/m.exec(part)[1], file = path.join(folder, name), added = /^new file mode/m.test(part);
	const before = added ? [''] : fs.readFileSync(file, 'utf8').split('\n'), after = []; // a text that ends with a line break ends with ''
	let at = 0, old = 0, now = 0, last = '', open = { ' ': false, '-': false, '+': false }; // open: this side ends without a line break
	const wrong = why => { console.error(`${name}:${at + 1}: ${why}`); process.exit(1); };
	for (const line of lines.slice(lines.findIndex(line => line.startsWith('@@')))) {
		const kind = line[0], text = line.slice(1), head = /^@@ -(\d+)(?:,\d+)? \+\d+(?:,\d+)? @@/.exec(line);
		if (head) { const to = Math.max(0, head[1] - 1); if (to < at) wrong('the parts of the patch are not in order'); after.push(...before.slice(at, to)); at = to; continue; }
		if (kind === '\\') { open[last] = true; continue; }
		if (kind === undefined) continue;
		if (kind !== '+') { if (before[at] !== text) wrong(`the patch expects "${text}", there is "${before[at]}"`); at++; old++; }
		if (kind !== '-') { after.push(text); now++; }
		last = kind;
	}
	after.push(...before.slice(at));
	const was = open[' '] || open['-'], is = open[' '] || open['+'];
	if (was && !is) after.push(''); else if (is && !was && after.pop() !== '') wrong('the end of the file is not as the patch expects it');
	fs.mkdirSync(path.dirname(file), { recursive: true }); fs.writeFileSync(file, after.join('\n')); count++;
}
if (!count) { console.error(`${patch} changes nothing`); process.exit(1); }
console.log(`${count} files changed`);
