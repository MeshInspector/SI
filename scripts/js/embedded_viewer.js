const EMBEDDED_VIEWER_EVENT_TYPE = {
  // Viewer wasm dependencies
  WAIT_UNTIL_AUTHENTICATION: 'embedded-viewer:wait-until-authenticated',

  // Viewer iframe events
  INITIALIZED: 'embedded-viewer:initialized',
  AUTHENTICATION: 'embedded-viewer:authentication',
  AUTHENTICATION_SUCCESS: 'embedded-viewer:authentication-success',
  LOGOUT: 'embedded-viewer:logout',

  // Viewer native events
  SETUP_STATUS_CHANGED: 'embedded-viewer:setup-status-changed',
  EDIT_MODE_ENTERED: 'embedded-viewer:edit-mode-entered',
  EDIT_MODE_EXITED: 'embedded-viewer:edit-mode-exited',
  REVISION_SAVED: 'embedded-viewer:revision-saved',
};
window.EMBEDDED_VIEWER_EVENT_TYPE = EMBEDDED_VIEWER_EVENT_TYPE;

class SiEmbeddedViewer {
  static waitingForAuthentication = false

  static messageHandlers = {
    [EMBEDDED_VIEWER_EVENT_TYPE.AUTHENTICATION]: SiEmbeddedViewer.handleAuthentication,
    [EMBEDDED_VIEWER_EVENT_TYPE.LOGOUT]: SiEmbeddedViewer.handleLogout,
  }

  static sendMessageToParent(type, payload) {
    window.parent?.postMessage({
      type,
      payload,
    }, '*');
  }

  static handleAuthentication(payload) {
    try {
      const { refreshToken, idToken, clientId } = payload || {};
      const { email } = SiEmbeddedViewer.decodeJWT(idToken);
      localStorage.setItem('refresh_token', refreshToken);
      localStorage.setItem('client_id', clientId);
      localStorage.setItem('email', email);
      SiEmbeddedViewer.sendMessageToParent(EMBEDDED_VIEWER_EVENT_TYPE.AUTHENTICATION_SUCCESS, null);
      if (SiEmbeddedViewer.waitingForAuthentication) {
        SiEmbeddedViewer.waitingForAuthentication = false;
        Module?.removeRunDependency(EMBEDDED_VIEWER_EVENT_TYPE.WAIT_UNTIL_AUTHENTICATION);
      }
    } catch (error) {
      console.error('[SiEmbeddedViewer] Error handling authentication', error);
    }
  }

  static handleLogout() {
    try {
      localStorage.removeItem('refresh_token');
      localStorage.removeItem('client_id');
      localStorage.removeItem('email');
    } catch (error) {
      console.error('[SiEmbeddedViewer] Error handling logout', error);
    }
  }

  static handleMessage(event) {
    try {
      const { type, payload } = event?.data || event?.detail || {};
      const handler = type ? SiEmbeddedViewer.messageHandlers[type] : null;
      handler?.(payload);
    } catch (error) {
      console.error('[SiEmbeddedViewer] Error handling message', error);
    }
  }

  static handleSetupStatusChanged(event) {
    try {
      const payload = event?.detail || {};
      SiEmbeddedViewer.sendMessageToParent(EMBEDDED_VIEWER_EVENT_TYPE.SETUP_STATUS_CHANGED, payload);
    } catch (error) {
      console.error('[SiEmbeddedViewer] Error handling setup status changed', error);
    }
  }

  static decodeJWT(token) {
    try {
      const base64Url = token.split('.')[1];
      const base64 = base64Url.replace(/-/g, '+').replace(/_/g, '/');
      const jsonPayload = decodeURIComponent(window.atob(base64).split('').map((c) => {
        return '%' + ('00' + c.charCodeAt(0).toString(16)).slice(-2);
      }).join(''));

      return JSON.parse(jsonPayload);
    } catch (error) {
      console.error('[SiEmbeddedViewer] Error decoding JWT', error);
      throw error;
    }
  }

  static linkCarriesToken() {
    const params = new URLSearchParams(window.location.search);
    return Boolean(params.get('ref') || params.get('token'));
  }

  static waitForAuthentication() {
    if (SiEmbeddedViewer.linkCarriesToken()) return;
    SiEmbeddedViewer.waitingForAuthentication = true;
    Module.addRunDependency(EMBEDDED_VIEWER_EVENT_TYPE.WAIT_UNTIL_AUTHENTICATION);
  }

  static initialize() {
    window.addEventListener('message', SiEmbeddedViewer.handleMessage);
    window.addEventListener(EMBEDDED_VIEWER_EVENT_TYPE.SETUP_STATUS_CHANGED, SiEmbeddedViewer.handleSetupStatusChanged);
    window.addEventListener(EMBEDDED_VIEWER_EVENT_TYPE.EDIT_MODE_ENTERED, () => {
      SiEmbeddedViewer.sendMessageToParent(EMBEDDED_VIEWER_EVENT_TYPE.EDIT_MODE_ENTERED, null);
    });
    window.addEventListener(EMBEDDED_VIEWER_EVENT_TYPE.EDIT_MODE_EXITED, () => {
      SiEmbeddedViewer.sendMessageToParent(EMBEDDED_VIEWER_EVENT_TYPE.EDIT_MODE_EXITED, null);
    });
    window.addEventListener(EMBEDDED_VIEWER_EVENT_TYPE.REVISION_SAVED, (e) => {
      SiEmbeddedViewer.sendMessageToParent(EMBEDDED_VIEWER_EVENT_TYPE.REVISION_SAVED, e.detail ?? null);
    });
    SiEmbeddedViewer.sendMessageToParent(EMBEDDED_VIEWER_EVENT_TYPE.INITIALIZED, null);
  }
}
window.SiEmbeddedViewer = SiEmbeddedViewer;
