var Module = createSmileInspectorModule({
    preRun: [() => {
        SiEmbeddedViewer.waitForAuthentication();
        SiEmbeddedViewer.initialize();
    }],
});
