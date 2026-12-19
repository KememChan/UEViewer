import fs from 'node:fs';
import path from 'node:path';

const LOCAL_FILES = ['umodel.cfg', 'umodel_games.cfg', 'imgui.ini'];

export function snapshotLocalConfig(repoRoot) {
  return LOCAL_FILES.map((name) => {
    const file = path.join(repoRoot, name);
    try {
      return { file, exists: true, data: fs.readFileSync(file) };
    } catch {
      return { file, exists: false, data: null };
    }
  });
}

export function restoreLocalConfig(snapshot) {
  for (const entry of snapshot) {
    try {
      if (entry.exists) fs.writeFileSync(entry.file, entry.data);
      else fs.rmSync(entry.file, { force: true });
    } catch {}
  }
}

export function guardLocalConfig(repoRoot) {
  const snapshot = snapshotLocalConfig(repoRoot);
  process.on('exit', () => restoreLocalConfig(snapshot));
  return snapshot;
}
