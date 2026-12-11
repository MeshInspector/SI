var postWasmLoad = function () {
  const params = new URLSearchParams(location.search)

  if (!params.get('caseCode')) {
    console.log('No case code found. Opening empty SI app.')
    return
  }

  // the whole query goes to the application: it reads the keys it knows and says so about the rest
  console.log('[postWasmLoad] frontend open case:', params.get('caseCode'))
  Module.ccall('openCaseFromWebQuery', 'number', ['string'], [location.search])
}
