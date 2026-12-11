// Intercept fetch to automatically cache all requests
if (typeof window !== "undefined" && typeof caches !== "undefined") {
  const CACHE_NAME = "wasm-cache";
  const EXPIRES_DEFAULT_DAYS = 7;
  const EXPIRATION_STORAGE_KEY = "wasm-cache-expiration";
  const DAY_IN_MS = 24 * 60 * 60 * 1000;

  function getExpirationData() {
    try {
      const data = localStorage.getItem(EXPIRATION_STORAGE_KEY);
      return data ? JSON.parse(data) : {};
    } catch (e) {
      return {};
    }
  }

  function saveExpirationData(data) {
    try {
      localStorage.setItem(EXPIRATION_STORAGE_KEY, JSON.stringify(data));
    } catch (e) {
      console.error("Failed to save expiration data:", e);
    }
  }

  function setExpiresAt(url, days = EXPIRES_DEFAULT_DAYS) {
    const expiresData = getExpirationData();
    expiresData[url] = new Date().getTime() + days * DAY_IN_MS;
    saveExpirationData(expiresData);
  }

  async function cleanExpiredCache() {
    console.time("Expired cache cleaning");
    try {
      const cache = await caches.open(CACHE_NAME);
      const requests = await cache.keys();
      const expiresData = getExpirationData();
      const currentTime = new Date().getTime();
      let hasChanges = false;

      for (let i = 0; i < requests.length; i++) {
        const request = requests[i];
        const url = request.url;
        const expiresAt = expiresData[url];

        if (expiresAt && currentTime > expiresAt) {
          console.log("removing expired cache entry:", url);
          await cache.delete(request);
          delete expiresData[url];
          hasChanges = true;
        }
      }

      if (hasChanges) {
        saveExpirationData(expiresData);
      }
    } catch (e) {
      console.error("Failed to clean expired cache:", e);
    }
  }

  // Clean expired cache on app startup
  cleanExpiredCache().then(() => console.timeEnd("Expired cache cleaning"));

  const originalFetch = window.fetch;
  window.fetch = async function (input, init) {
    const request = input instanceof Request ? input : new Request(input, init);

    const isWasm = request.url.endsWith(".wasm") || request.url.endsWith(".wasm.gz");
    const isWasmData = request.url.endsWith(".data") || request.url.endsWith(".data.gz");
    const origin = window.location.origin;
    const isRemoteRun = origin.includes("smileinspector.io");

    const shouldCache = isRemoteRun && (isWasm || isWasmData);

    // Check cache first
    if (shouldCache) {
      try {
        const cachedResponse = await caches.match(request);
        if (cachedResponse) {
          console.log("returning cached response for:", request.url);
          return cachedResponse;
        }
      } catch (e) {
        console.warn("Cache read failed:", e);
      }
    }

    // Fetch from network
    console.log("fetching network response for:", request.url);
    const networkResponse = await originalFetch(request, init);

    // Cache responses
    if (networkResponse?.status === 200 && shouldCache) {
      try {
        const cache = await caches.open(CACHE_NAME);
        console.log("caching response for:", request.url);
        await cache.put(request, networkResponse.clone());
        setExpiresAt(request.url);
      } catch (e) {
        console.warn("Cache write failed:", request.url, e);
      }
    }

    return networkResponse;
  };
}
