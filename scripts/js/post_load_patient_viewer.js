var postWasmLoad = function () {
  const params = new URLSearchParams(location.search)
  const caseCode = params.get('caseCode')
  const ref = params.get('ref')

  if (!caseCode) {
    console.error(`[postWasmLoad] frontend error - caseCode argument is absent or empty: "${caseCode}".`)
    return
  }
  if (!ref) {
    console.error(`[postWasmLoad] frontend error - ref argument is absent or empty: "${ref}".`)
    return
  }

  // the whole query goes to the application, as from the main one and the viewer: caseCode, ref and
  // revisionUid are read there, a '+' of the token left as it is
  console.log('[postWasmLoad] frontend open case:', caseCode)
  Module.ccall('openCaseFromWebQuery', 'number', ['string'], [location.search])
}
