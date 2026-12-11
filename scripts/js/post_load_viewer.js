var postWasmLoad = function () {
  const params = new URLSearchParams(location.search)
  const caseCode = params.get('caseCode')

  if (!caseCode) {
    console.error(`[postWasmLoad] frontend error - caseCode argument is absent or empty: "${caseCode}".`)
    return
  }

  // Stands in for the "/si" passcode, which browsers that bind "/" to find never pass to the viewer.
  if (params.get('devmode') === '1') {
    Module.ccall('setDeveloperModeFromWeb', 'number', ['number'], [1])
  }

  // the whole query goes to the application, as from the main one: revisionUid, allowedRevisionUids,
  // createRevisionFromUid and whatever comes next are read there
  console.log('[postWasmLoad] frontend open case:', caseCode)
  Module.ccall('openCaseFromWebQuery', 'number', ['string'], [location.search])
}
