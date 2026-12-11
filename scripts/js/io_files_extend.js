const wait = async (ms = 200) => new Promise(resolve => setTimeout(resolve, ms));

window.ioFilesDirHandle = null;
window.ioFilesError = null;
window.ioFilesVirtualFsDir = null;
window.prevSize = 0;
window.isDirectoryPickerAvailable = false;

class IoFilesError extends Error {
  code = 'IoFiles';
  message = 'Error';
  description = '';

  constructor(msg = null) {
    super()
    this.description = msg;
  }

  asStr = () => {
    return JSON.stringify({
      code: this.code,
      message: this.message,
      description: this.description,
    });
  }
}

class PickerNotAvailableError extends IoFilesError {
  code = 'PickerNotAvailable';
  message = 'Directory Picker is not available';
}

class PickerAbortedError extends IoFilesError {
  code = 'PickerAborted';
  message = 'Directory Picker aborted';
}

class FileReadError extends IoFilesError {
  code = 'FileRead';
  message = 'Read file from directory failed';
}

class FileSaveError extends IoFilesError {
  code = 'FileSave';
  message = 'Save file to FS failed';
}

class FileDeleteError extends IoFilesError {
  code = 'FileDeleteError';
  message = 'Delete file from FS failed';
}

const tryPickDirectory = async () => {
  if (!('showDirectoryPicker' in window)) {
    return new PickerNotAvailableError();
  }
  try {
    window.ioFilesDirHandle = await window.showDirectoryPicker({ mode: 'readwrite' });
    window.isDirectoryPickerAvailable = true;
  } catch (err) {
    console.error('[WASM] Error picking directory:', err);
    if (err.name === 'AbortError') {
      return new PickerAbortedError();
    }
    return new PickerNotAvailableError(err.toString());
  }
  return null;
};

const initDirectoryAccess = async (virtualFsDir = '/') => {
  console.log('initDirectoryAccess: ', virtualFsDir);
  window.ioFilesError = null;
  const error = await tryPickDirectory();
  window.ioFilesError = error;
  if (!error) {
    window.ioFilesVirtualFsDir = virtualFsDir.startsWith('/') ? `${virtualFsDir}` : `/${virtualFsDir}`;
    FS.createPath('/', window.ioFilesVirtualFsDir);
    console.log('[WASM] Directory access OK:', { virtualFsDir });
  }
  Module.ccall('emsInitDirectoryAccessCallback', 'void', ['string', 'string'], [error ? error.asStr() : '', window.ioFilesVirtualFsDir]);
};
window.initDirectoryAccess = initDirectoryAccess;

const preventNotInitializedDirectory = async () => {
  return !window.ioFilesError && !!window.ioFilesVirtualFsDir;
};

const readDirectoryFile = async (filename) => {
  const isPrevented = await preventNotInitializedDirectory();
  if (!isPrevented) {
    console.log('readDirectoryFile: isPrevented == false')
    return Module.ccall('emsReadDirectoryFileCallback', 'void', ['string', 'string'], [window.ioFilesError.asStr(), filename]);
  }
  let error = '';
  try {
    const fileHandle = await ioFilesDirHandle.getFileHandle(filename);
    const file = await fileHandle.getFile();
    const uint8Array = new Uint8Array(await file.arrayBuffer());
    const localPath = `${window.ioFilesVirtualFsDir}/${filename}`;
    FS.writeFile(localPath, uint8Array);
    console.log('[WASM] File read:', { filename, localPath });
  } catch (e) {
    error = new FileReadError(e.toString());
    console.error('[WASM] readDirectoryFile:', error.asStr());
  }
  Module.ccall('emsReadDirectoryFileCallback', 'void', ['string', 'string'], [error ? error.asStr() : '', filename]);
};
window.readDirectoryFile = readDirectoryFile;

const saveDirectoryFile = async (filename) => {
  const isPrevented = await preventNotInitializedDirectory();
  if (!isPrevented) {
    return Module.ccall('emsSaveDirectoryFileCallback', 'void', ['string', 'string'], [window.ioFilesError.asStr(), filename]);
  }
  let waitedFor = 0;

  const waitFileReadiness = async (localpath) => {
    console.log('waitedFor: ', waitedFor);
    // 30 sec
    if (waitedFor * 200 > 6000) {
      return Promise.reject('Cannot find file');
    }
    if (!FS.analyzePath(localpath).exists || !FS.stat(localpath).size) {
      await wait();
      waitedFor++;
      return waitFileReadiness(localpath);
    }
  };

  const saveFile = async (filename, localpath) => {
    try {
      const fileHandle = await ioFilesDirHandle.getFileHandle(filename, { create: true });
      const writable = await fileHandle.createWritable();
      const content = FS.readFile(localpath);
      await writable.write(content);
      await writable.close();
      console.log('[WASM] File saved:', { filename, localpath });
    } catch (err) {
      console.error('[WASM] Error saving file:', err);
      throw err;
    }
  }

  let error = '';
  try {
    window.prevSize = 0;
    const filePath = `${window.ioFilesVirtualFsDir}/${filename}`;
    await waitFileReadiness(filePath);
    await saveFile(filename, filePath);
  } catch (e) {
    error = new FileSaveError(e.toString());
    console.error('[WASM] saveDirectoryFile:', error.asStr());
  }
  Module.ccall('emsSaveDirectoryFileCallback', 'void', ['string', 'string'], [error ? error.asStr() : '', filename]);
};
window.saveDirectoryFile = saveDirectoryFile;

const deleteDirectoryFile = async (filename) => {
  let error = '';
  try {
    const fileHandle = await window.ioFilesDirHandle.getFileHandle(filename);
    await fileHandle.remove();
    console.log('[WASM] File removed:', { filename });
  } catch (e) {
    error = new FileDeleteError(`${e.toString()} File: ${filename}`);
    console.error('[WASM] deleteDirectoryFile:', error.asStr());
  }
  Module.ccall('emsDeleteDirectoryFileCallback', 'void', ['string', 'string'], [error ? error.asStr() : '', filename]);
};
window.deleteDirectoryFile = deleteDirectoryFile;
