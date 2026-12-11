var Module = createSmileInspectorModule({
  preRun: [function () {
    var auth = window.SmileInspectorAuth;
    if (!auth || !auth.ready) return;
    Module.addRunDependency('si-auth');
    auth.ready.finally(function () { Module.removeRunDependency('si-auth'); });
  }],
});
