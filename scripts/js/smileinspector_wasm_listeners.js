window.clipboardCapturerID = null;

var smileInspectorResizeCallBack = function () {
    // slightly modified MR resize handler (decreased heights only)
    document.getElementById("canvas").setAttribute('style', 'width: 100%;height: 100%;');
    Module.ccall('resizeEmsCanvas', 'number', ['number', 'number'], [window.innerWidth, window.innerHeight]);
    document.getElementById("canvas").setAttribute('style', 'width: 100%;height: 100%;');
    // calc twice (for instant update)
    var rect = window.document.body.getBoundingClientRect();
    Module.ccall('resizeEmsCanvas', 'number', ['number', 'number'], [rect.width, rect.height]);
    document.getElementById("canvas").setAttribute('style', 'width: 100%;height: 100%; visibility: visible');
};

var smileInspectorPasteHandler = function (event) {
    let capturerID = window.clipboardCapturerID
    if (Module._emsGetPointerSize && (Module._emsGetPointerSize() == 8))
        capturerID = BigInt(window.clipboardCapturerID);

    Module.ccall('pasteSICallback', 'number', ['string', 'number'], [event.clipboardData.getData('text/plain'), capturerID]);
};

var setSmileInspectorPasteCallBack = function (user_data) {
    window.clipboardCapturerID = user_data;
    document.addEventListener('paste', smileInspectorPasteHandler);
};

var removeSmileInspectorPasteCallBack = function () {
    window.clipboardCapturerID = null;
    document.removeEventListener('paste', smileInspectorPasteHandler);
};

var smileInspectorRegisterCallbacks = function () {
    smileInspectorResizeCallBack();
    window.addEventListener('resize', smileInspectorResizeCallBack);
    window.addEventListener('orientationchange', smileInspectorResizeCallBack);
};

