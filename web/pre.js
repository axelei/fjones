// Saved games and settings live in /save, which is kept in the browser's
// storage (IndexedDB): loaded before the game starts, copied back as it runs.
Module['preRun'] = [].concat(Module['preRun'] || [], function () {
  FS.mkdir('/save');
  FS.mount(IDBFS, {}, '/save');
  addRunDependency('save');
  FS.syncfs(true, function (err) {
    if (err) console.warn('Saved games could not be read', err);
    removeRunDependency('save');
  });
});

var fjSyncing = false;
Module['fjSync'] = function () {
  if (fjSyncing) return;
  fjSyncing = true;
  FS.syncfs(false, function (err) {
    fjSyncing = false;
    if (err) console.warn('Saved games could not be kept', err);
  });
};
