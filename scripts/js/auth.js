(() => {
  const LS_REFRESH_TOKEN = 'refresh_token'
  const LS_EMAIL = 'email'
  const LS_CLIENT_ID = 'client_id'

  const SS_RETURN_TO = 'si-auth:return-to'
  const SS_ATTEMPTS = 'si-auth:attempts'

  const config = window.SmileInspectorAuthConfig || {}

  const logInfo = (...args) => console.log('[SiAuth]', ...args)
  const logError = (...args) => console.error('[SiAuth]', ...args)

  const write = (key, value) => {
    try {
      if (value) localStorage.setItem(key, value)
      else localStorage.removeItem(key)
    } catch (error) {
      logError('localStorage write failed for', key, error)
    }
  }

  const read = (key) => {
    try {
      return localStorage.getItem(key)
    } catch (error) {
      logError('localStorage read failed for', key, error)
      return null
    }
  }

  const sessionWrite = (key, value) => {
    try {
      if (value) sessionStorage.setItem(key, value)
      else sessionStorage.removeItem(key)
    } catch (error) {
      logError('sessionStorage write failed for', key, error)
    }
  }

  const sessionRead = (key) => {
    try {
      return sessionStorage.getItem(key)
    } catch (error) {
      logError('sessionStorage read failed for', key, error)
      return null
    }
  }

  const runCognito = () => {
    const clientId = config.cognitoClientId
    if (!clientId) return logInfo('cognitoClientId is empty; leaving stored credentials as they are')
    write(LS_CLIENT_ID, clientId)
    if (!window.Cookies || typeof window.Cookies !== 'object') return logInfo('js-cookie is unavailable')
    if (typeof jwtDecode !== 'function') return logInfo('jwt-decode is unavailable')

    const lastAuthUser = Cookies.get(`CognitoIdentityServiceProvider.${clientId}.LastAuthUser`)
    if (!lastAuthUser) return logInfo('LastAuthUser cookie is absent')

    write(LS_REFRESH_TOKEN, Cookies.get(`CognitoIdentityServiceProvider.${clientId}.${lastAuthUser}.refreshToken`))

    const idToken = Cookies.get(`CognitoIdentityServiceProvider.${clientId}.${lastAuthUser}.idToken`)
    if (!idToken) return logInfo('idToken cookie is absent')

    try {
      write(LS_EMAIL, jwtDecode(idToken).email)
    } catch (error) {
      logError('failed to decode idToken', error)
      write(LS_EMAIL, null)
    }
  }

  const runKeycloak = async () => {
    const { keycloakUrl, keycloakRealm, keycloakClientId } = config
    if (!keycloakUrl || !keycloakRealm || !keycloakClientId) {
      return logError('keycloak selected but keycloakUrl/keycloakRealm/keycloakClientId are incomplete')
    }
    if (!window.oidc || typeof oidc.UserManager !== 'function') {
      return logError('oidc-client-ts is unavailable')
    }

    const authority = `${keycloakUrl.replace(/\/+$/, '')}/realms/${keycloakRealm}`

    const userManager = new oidc.UserManager({
      authority,
      client_id: keycloakClientId,
      // Origin root, not the runtime subdirectory: wasm_runtime_redirect.js forwards
      // location.search into /mt32/, so one registered redirect URI covers every variant.
      redirect_uri: `${window.location.origin}/`,
      post_logout_redirect_uri: `${window.location.origin}/`,
      response_type: 'code',
      scope: 'openid profile email offline_access',
      userStore: new oidc.WebStorageStateStore({ store: window.localStorage }),
      // Silent renew needs a cross-origin iframe, which COEP require-corp blocks;
      // the wasm module refreshes from the refresh token instead.
      automaticSilentRenew: false,
    })
    window.SmileInspectorAuth.userManager = userManager

    // A top-level navigation to the provider, not the module's async logout request, is what
    // reliably ends the SSO session: the request is cancelled when the page unloads.
    window.SmileInspectorAuth.signOut = async () => {
      write(LS_REFRESH_TOKEN, null)
      write(LS_CLIENT_ID, null)
      write(LS_EMAIL, null)
      sessionWrite(SS_RETURN_TO, null)
      sessionWrite(SS_ATTEMPTS, null)
      await userManager.signoutRedirect()
    }

    const storeUser = (user) => {
      write(LS_REFRESH_TOKEN, user.refresh_token)
      write(LS_CLIENT_ID, keycloakClientId)
      write(LS_EMAIL, user.profile && user.profile.email)
    }

    // Keycloak returns to the bare redirect_uri, so the caller's own path and query string
    // (/st/, caseCode, noredirect, ...) only survive the round trip out of band.
    // Returns true when the page is being replaced.
    const restoreLocation = (canLeave = true) => {
      const returnTo = sessionRead(SS_RETURN_TO)
      sessionWrite(SS_RETURN_TO, null)
      if (returnTo) {
        const target = new URL(returnTo, window.location.href)
        // The root's runtime redirect may have picked another build than the one the user opened.
        if (canLeave && target.origin === window.location.origin && target.pathname !== window.location.pathname) {
          window.location.replace(target.href)
          return true
        }
        history.replaceState({}, document.title, window.location.pathname + target.search + target.hash)
        return false
      }

      const rest = new URLSearchParams(window.location.search)
      for (const key of ['code', 'state', 'session_state', 'iss', 'error', 'error_description']) rest.delete(key)
      const query = rest.toString()
      history.replaceState({}, document.title, window.location.pathname + (query ? `?${query}` : '') + window.location.hash)
      return false
    }

    // Keeps the module waiting while the page is replaced.
    const leavingPage = () => new Promise(() => {})

    const startLogin = () => {
      const attempts = Number(sessionRead(SS_ATTEMPTS)) || 0
      if (attempts >= 2) {
        sessionWrite(SS_ATTEMPTS, null)
        return logError('two consecutive sign-ins produced no session; not redirecting again')
      }
      sessionWrite(SS_ATTEMPTS, String(attempts + 1))
      sessionWrite(SS_RETURN_TO, window.location.pathname + window.location.search + window.location.hash)
      return userManager.signinRedirect()
    }

    const signedIn = (message) => {
      sessionWrite(SS_ATTEMPTS, null)
      return logInfo(message, read(LS_EMAIL))
    }

    const params = new URLSearchParams(window.location.search)

    if (params.has('error')) {
      logError('keycloak returned an error:', params.get('error'), params.get('error_description'))
      await userManager.removeUser()
      // No automatic retry: bouncing back to Keycloak after a failed authorization loops forever,
      // and opening the original path again would start a new sign-in there.
      return restoreLocation(false)
    }

    if (params.has('code') && params.has('state')) {
      let user = null
      try {
        user = await userManager.signinRedirectCallback()
      } catch (error) {
        logError('failed to complete the keycloak callback', error)
      }

      if (user) {
        storeUser(user)
        signedIn('signed in as')
        return restoreLocation() ? leavingPage() : undefined
      }

      if (restoreLocation()) return leavingPage()
    }

    const user = await userManager.getUser()

    if (user && !read(LS_REFRESH_TOKEN)) {
      // WebAuthorization::signOut removes exactly this key, so its absence next to a stored
      // session means the module signed out; restoring the token would undo that.
      logInfo('stored session without refresh_token: signed out; starting a fresh login')
      await userManager.removeUser()
      return startLogin()
    }

    if (user && user.refresh_token) {
      storeUser(user)
      return signedIn('restored session for')
    }

    return startLogin()
  }

  let resolveReady
  window.SmileInspectorAuth = {
    ready: new Promise((resolve) => {
      resolveReady = resolve
    }),
  }

  const run = async () => {
    if (config.authProvider === 'keycloak') return runKeycloak()
    runCognito()
  }

  run()
    .catch((error) => logError('authentication failed', error))
    .finally(() => resolveReady())
})()
