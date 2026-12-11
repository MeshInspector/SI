function createPrint() {
    const output = document.getElementById('output');

    if (output) {
        output.value = '';
    }

    return function print(text) {
        let value = text;

        if (arguments.length > 1) {
            value = Array.prototype.slice.call(arguments).join(' ');
        }

        console.log(value);

        if (output) {
            output.value += value + '\n';
            output.scrollTop = output.scrollHeight;
        }
    };
}

function createPrintErr() {
    return function printErr(text) {
        let value = text;

        if (arguments.length > 1) {
            value = Array.prototype.slice.call(arguments).join(' ');
        }

        console.error(value);
    };
}

function createCanvas() {
    const canvas = document.getElementById('canvas');

    canvas.addEventListener('webglcontextlost', function onWebGlContextLost(event) {
        alert('WebGL context lost. You will need to reload the page.');
        event.preventDefault();
    }, false);

    return canvas;
}

function createSetStatus() {
    const lastStatusUpdate = {
        time: Date.now(),
        text: '',
    };

    return function setStatus(text) {
        if (text === lastStatusUpdate.text) {
            return;
        }

        if (typeof text === 'string' && text.includes('(') && Date.now() - lastStatusUpdate.time < 30) {
            return;
        }

        lastStatusUpdate.time = Date.now();
        lastStatusUpdate.text = text;
    };
}

function createSmileInspectorModule(config) {
    const {
        preRun = [],
        onRuntimeInitialized,
    } = config || {};
    const wasmLoader = window.SmileInspectorWasmLoader || null;

    const module = {
        preRun,
        postRun: function () {
            setTimeout(smileInspectorRegisterCallbacks, 0);
            updateCalculateMouseEvent();
            postWasmLoad();
        },
        print: createPrint(),
        printErr: createPrintErr(),
        canvas: createCanvas(),
        onRuntimeInitialized: function () {
            console.log('on runtime initalized');
            onRuntimeInitialized?.();
        },
        onAbort: function (reason) {
            wasmLoader?.markError('Module aborted: ' + (reason || 'see JavaScript console'));
        },
        setStatus: createSetStatus(),
        totalDependencies: 0,
        monitorRunDependencies: function (count) {
            this.totalDependencies = Math.max(this.totalDependencies, count);
            module.setStatus(
                count
                    ? 'Preparing... (' + (this.totalDependencies - count) + '/' + this.totalDependencies + ')'
                    : 'All downloads complete.'
            );
        },
    };

    module.setStatus('Downloading...');

    return module;
}
