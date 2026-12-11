var openWasmCaseDialogImpl = function (path, openedCallback, isDialog) {
    console.log("openWasmFolderDialog");

    var caption = isDialog ? "Select Folder" : "Select Case";
    var {overlay, popup} = createOverlayPopup('show_browse_folder_dialog_id', caption, 400, 150);

    var file_selector_label = document.createElement('label');
    file_selector_label.setAttribute('for', 'FolderSelectorTag');
    file_selector_label.setAttribute('style', 'position:absolute;top:50%;left:50%;transform:translate(-50%,50%);width: 120px;  height: 28px; border-radius: 4px;');
    file_selector_label.setAttribute('class', 'button');

    var file_selector_label_text = document.createElement('div');
    file_selector_label_text.innerHTML = path;
    file_selector_label_text.setAttribute('class', 'unselectable');
    file_selector_label_text.setAttribute('style', 'position:absolute;top:50%;left:50%;transform:translate(-50%,-50%);font-size: 14px;  font-weight: 600;  font-stretch: normal;  font-style: normal;  line-height: normal;  letter-spacing: normal;  text-align: center;  color: #fff;');

    var file_selector = document.createElement('input');
    file_selector.setAttribute('type', 'file');
    file_selector.setAttribute('id', 'FolderSelectorTag');
    file_selector.setAttribute('style', 'display: none;');
    file_selector.setAttribute('align', 'center');
    if (isDialog) {
        file_selector.setAttribute('webkitdirectory', '');
        file_selector.setAttribute('multiple', '');
    }
    file_selector.addEventListener(
        'change',
        function (e) {
            smileInspectorOnFileDialogFinished(e, openedCallback, !isDialog);
        },
        false
    );

    file_selector_label.appendChild(file_selector_label_text);
    file_selector_label.appendChild(file_selector);

    popup.appendChild(file_selector_label);
    overlay.appendChild(popup);

    removeKeyboardEvents();
    document.body.appendChild(overlay);
};

// native endpoint
var openWasmFolderDialog = function (path, length) {
    var basePath = UTF8ToString(path, length);

    openWasmCaseDialogImpl(basePath, (path) => {
        var pathRaw = allocateUTF8(path);

        const res = Module.ccall('emsFolderOpened', 'number', ['Int8Array'], [pathRaw]);
        _free(pathRaw);
        return res;
    }, true);
}

// js endpoints
var openWasmFolderDialogWithCallback = function (path, callback) {
    openWasmCaseDialogImpl(path, callback, true);
}

var openWasmSingleCaseDialog = function (path, callback) {
    openWasmCaseDialogImpl(path, callback, false);
}


var smileInspectorOnFileDialogFinished = function (e, postCallback, singleFile) {
    if (!GLFW.active) {
        addKeyboardEvents();
        document.getElementById('show_browse_folder_dialog_id').remove();
        return;
    }
    if (!e.target || !e.target.files || e.target.files.length == 0) {
        addKeyboardEvents();
        document.getElementById('show_browse_folder_dialog_id').remove();
        return;
    }
    e.preventDefault();
    var count = e.target.files.length;
    var written = 0;
    var drop_dir = "Cases";
    FS.createPath("/", drop_dir);

    function save(file) {
        var path = "/".concat(drop_dir).concat("/").concat(singleFile ? file.name : file.webkitRelativePath);
        var folder = path.substring(0, path.lastIndexOf('/'));
        FS.createPath("/", folder);
        var reader = new FileReader();
        reader.onloadend = (e => {
            if (reader.readyState != 2) {
                ++written;
                out("failed to read opened file: " + file.name + ": " + reader.error);
                return;
            }
            var data = e.target.result;
            FS.writeFile(path, new Uint8Array(data));
            if (++written === count) {
                if (!singleFile) {
                    path = file.webkitRelativePath.split('/').shift();
                }

                const res = postCallback(path);
            }
        });
        reader.readAsArrayBuffer(file);
    }

    for (var i = 0; i < count; ++i) {
        save(e.target.files[i]);
    }
    addKeyboardEvents();
    document.getElementById('show_browse_folder_dialog_id').remove();
    return false;
};
