const can_use_memory64 = function () {
  // https://github.com/GoogleChromeLabs/wasm-feature-detect
  return WebAssembly.validate(new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0, 5, 3, 1, 4, 1]))
}

const can_use_threads = function () {
  return window.crossOriginIsolated && typeof SharedArrayBuffer !== 'undefined'
}

const get_wasm_runtime_capabilities = function () {
  return {
    threads: can_use_threads(),
    memory64: can_use_memory64(),
  }
}

const matches_wasm_runtime_variant = function (runtimeVariant, capabilities) {
  if (runtimeVariant.requiresThreads && !capabilities.threads)
    return false

  if (runtimeVariant.requiresMemory64 && !capabilities.memory64)
    return false

  return true
}

const normalize_runtime_pathname = function (pathname) {
  if (!pathname)
    return '/'

  let normalizedPathname = pathname
  if (!normalizedPathname.startsWith('/'))
    normalizedPathname = `/${normalizedPathname}`

  if (normalizedPathname.endsWith('/index.html'))
    normalizedPathname = normalizedPathname.slice(0, -'index.html'.length)
  else if (normalizedPathname === '/index.html')
    normalizedPathname = '/'

  if (!normalizedPathname.endsWith('/'))
    normalizedPathname = `${normalizedPathname}/`

  return normalizedPathname
}

const should_skip_wasm_runtime_redirect = function (redirectConfig) {
  const queryParams = new URLSearchParams(window.location.search)
  const bypassQueryParams = redirectConfig.disableRedirectQueryParams || ['noredirect', 'no_redirect']
  const matchedBypassQueryParam = bypassQueryParams.find((queryParam) => queryParams.has(queryParam))

  if (!matchedBypassQueryParam)
    return false

  console.info('[wasm_runtime_redirect] Skipping redirect because redirect bypass query parameter is present', {
    bypassQueryParam: matchedBypassQueryParam,
    currentPathname: window.location.pathname,
  })
  return true
}

const is_root_runtime_pathname = function (currentPathname, redirectConfig) {
  const rootPathnames = redirectConfig.rootPathnames || ['/', '/index.html']
  const normalizedCurrentPathname = normalize_runtime_pathname(currentPathname)
  return rootPathnames.some((rootPathname) => normalize_runtime_pathname(rootPathname) === normalizedCurrentPathname)
}

const find_current_runtime_variant = function (currentPathname, redirectConfig) {
  const normalizedCurrentPathname = normalize_runtime_pathname(currentPathname)
  return redirectConfig.variants.find(
    (runtimeVariant) => normalize_runtime_pathname(runtimeVariant.path) === normalizedCurrentPathname
  )
}

const redirect_to_wasm_runtime = function (redirectConfig) {

  if (!redirectConfig) {
    console.error('[wasm_runtime_redirect] Missing redirect config')
    return
  }

  if (!Array.isArray(redirectConfig.variants) || redirectConfig.variants.length === 0) {
    console.error('[wasm_runtime_redirect] Config.variants must be a non-empty array', redirectConfig)
    return
  }

  if (should_skip_wasm_runtime_redirect(redirectConfig))
    return

  const currentPathname = window.location.pathname
  const currentRuntimeVariant = find_current_runtime_variant(currentPathname, redirectConfig)
  const isRootPathname = is_root_runtime_pathname(currentPathname, redirectConfig)

  if (!isRootPathname && !currentRuntimeVariant) {
    console.info(
        '[wasm_runtime_redirect] Skipping redirect because current path is not a configured runtime pathname',
      {
        currentPathname,
        rootPathnames: redirectConfig.rootPathnames || ['/', '/index.html'],
        runtimePaths: redirectConfig.variants.map((runtimeVariant) => normalize_runtime_pathname(runtimeVariant.path)),
      }
    )
    return
  }

  const capabilities = get_wasm_runtime_capabilities()
  console.info('[wasm_runtime_redirect] Computed runtime capabilities', capabilities)

  const bestRuntimeVariant = redirectConfig.variants.find((runtimeVariant) => matches_wasm_runtime_variant(runtimeVariant, capabilities))
  if (!bestRuntimeVariant) {
    console.error(
      '[wasm_runtime_redirect] No runtime variant matched current capabilities',
      {
        capabilities,
        variants: redirectConfig.variants,
      }
    )
    return
  }

  if (!bestRuntimeVariant.path) {
    console.error(
      '[wasm_runtime_redirect] Matched runtime variant does not define a target path',
      {
        capabilities,
        variant: bestRuntimeVariant,
      }
    )
    return
  }

  const bestRuntimePath = normalize_runtime_pathname(bestRuntimeVariant.path)
  if (currentRuntimeVariant === bestRuntimeVariant) {
    console.info(
      '[wasm_runtime_redirect] Current runtime variant already matches the best available runtime',
      {
        capabilities,
        currentPathname,
        bestRuntimePath,
      }
    )
    return
  }

  const targetUrl = `${bestRuntimePath}${window.location.search}${window.location.hash}`
  console.info(
    '[wasm_runtime_redirect] Redirecting to runtime variant',
    {
      capabilities,
      variant: bestRuntimeVariant,
      targetUrl,
    }
  )
  window.location.replace(targetUrl)
}
