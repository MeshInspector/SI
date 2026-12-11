window.clipboardCapturerID = null;

var smileInspectorResizeCallBack = function () {
  const container = document.querySelector('.canvas-container');
  if (!container || !Module?.ccall) {
    return;
  }

  const rect = container.getBoundingClientRect();
  if (!rect.width || !rect.height) {
    return;
  }

  Module.ccall('resizeEmsCanvas', 'number', ['number', 'number'], [rect.width, rect.height]);
};

var smileInspectorPasteHandler = function (event) {
  let capturerID = window.clipboardCapturerID;

  if (Module._emsGetPointerSize && Module._emsGetPointerSize() == 8) {
    capturerID = BigInt(window.clipboardCapturerID);
  }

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
