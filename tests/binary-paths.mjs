import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'

const [file, ...roots] = process.argv.slice(2)
const binary = fs.readFileSync(file)
for (const dir of [...roots, os.homedir()]) {
  for (const prefix of new Set([dir, fs.realpathSync(dir)])) {
    if (prefix === path.parse(prefix).root) continue
    assert(!binary.includes(prefix + path.sep), 'Executable contains an absolute build or home path')
  }
}
