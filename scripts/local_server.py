from argparse import ArgumentParser
from http import server
from urllib.parse import urlsplit
import os
import shutil
import ssl
import subprocess
import sys
import tempfile

# Outside the folder the server serves, or the server would hand out its own private key
DEFAULT_CERT = os.path.join(os.path.expanduser('~'), '.smileinspector', 'local_server_cert.pem')
# Never served, whatever folder they lie in: a build folder may still hold the key committed before
KEY_FILE_SUFFIXES = ('.pem', '.key', '.p12', '.pfx')

# What the certificate is made with. A config file rather than -subj / -addext: Git for Windows' openssl
# would take "/CN=..." for a path and rewrite it, and -addext needs OpenSSL 1.1.1
CERT_CONFIG = """[req]
prompt = no
distinguished_name = name
x509_extensions = ext
[name]
CN = smileinspector.local
[ext]
subjectAltName = DNS:smileinspector.local, DNS:localhost, IP:127.0.0.1
basicConstraints = critical, CA:FALSE
keyUsage = critical, digitalSignature, keyEncipherment
extendedKeyUsage = serverAuth
"""


# Served in place of the file CI fills in, so the dev Keycloak values stay out of the repo and the deploy
LOCAL_AUTH_CONFIG = b"""window.SmileInspectorAuthConfig = {
  authProvider: 'keycloak',
  cognitoClientId: '',
  keycloakUrl: 'https://id.dev.smileinspector.io',
  keycloakRealm: 'main',
  keycloakClientId: 'smileinspector',
}
"""


class MyHTTPRequestHandler(server.SimpleHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'  # keep-alive: no TLS handshake per file
    extensions_map = {
        '': 'application/octet-stream',
        '.manifest': 'text/cache-manifest',
        '.html': 'text/html',
        '.png': 'image/png',
        '.jpg': 'image/jpg',
        '.svg': 'image/svg+xml',
        '.css': 'text/css',
        '.js': 'text/javascript',
        '.mjs': 'text/javascript',
        '.wasm': 'application/wasm',
        '.json': 'application/json',
        '.xml': 'application/xml',
    }

    def send_head(self):
        # the name of the file that would be opened: the URL is percent-decoded first, and Windows drops a
        # trailing dot or space, so "x%2Epem" and "x.pem." are x.pem; a colon would name an NTFS stream
        name = os.path.basename(self.translate_path(self.path)).lower().rstrip('. ')
        if ':' in name or name.endswith(KEY_FILE_SUFFIXES):
            self.send_error(404)
            return None
        return server.SimpleHTTPRequestHandler.send_head(self)

    def do_GET(self):
        if not urlsplit(self.path).path.endswith('/auth_config.js'):
            return server.SimpleHTTPRequestHandler.do_GET(self)

        self.send_response(200)
        self.send_header('Content-Type', 'text/javascript')
        self.send_header('Content-Length', str(len(LOCAL_AUTH_CONFIG)))
        self.send_header('Cache-Control', 'no-store')
        self.end_headers()
        self.wfile.write(LOCAL_AUTH_CONFIG)

    def end_headers(self):
        self.send_my_headers()

        server.SimpleHTTPRequestHandler.end_headers(self)

    def send_my_headers(self):
        self.send_header('Cross-Origin-Embedder-Policy', 'require-corp')
        self.send_header('Cross-Origin-Opener-Policy', 'same-origin')
     #self.send_header('Expires', '-1')
        self.send_header('Access-Control-Allow-Origin', '*')
     #self.send_header('Cross-Origin-Opener-Policy', 'same-origin');
     #self.send_header('Cross-Origin-Embedder-Policy', 'require-corp');
        self.send_header('Cross-Origin-Resource-Policy', 'cross-origin')
        # Set Content-Encoding: gzip only for wasm and data files
        if self.path.endswith('.gz'):
            self.send_header('Content-Encoding', 'gzip')


class ThreadingServer(server.ThreadingHTTPServer):
    request_queue_size = 128


def find_openssl():
    """openssl on PATH, or the one Git for Windows carries outside it, in usr/bin and mingw64/bin of its folder."""
    found = shutil.which('openssl')
    git = shutil.which('git')
    if found or not git or os.name != 'nt':
        return found
    # git.exe lies in cmd, bin or mingw64/bin of that folder, depending on the shell
    folder = os.path.dirname(os.path.realpath(git))
    for _ in range(3):
        folder = os.path.dirname(folder)
        for subfolder in ('usr', 'mingw64'):
            candidate = os.path.join(folder, subfolder, 'bin', 'openssl.exe')
            if os.path.isfile(candidate):
                return candidate
    return None


def expires_soon(path):
    """Whether the certificate at `path` ends within a day; unknown, without openssl, counts as no."""
    openssl = find_openssl()
    if not openssl:
        return False
    checked = subprocess.run([openssl, 'x509', '-checkend', '86400', '-noout', '-in', path], capture_output=True)
    return checked.returncode != 0


def make_certificate(path):
    """Makes a self-signed certificate for smileinspector.local at `path`, its unencrypted key in the same file.

    Each machine has its own: a private key is never committed, nor shipped with a build."""
    openssl = find_openssl()
    if not openssl:
        sys.exit(f"No certificate at '{path}', and no openssl to make one. Install OpenSSL (Git for Windows "
                 f"has one) or pass a certificate with its key in one PEM file through --cert")
    print(f"Making a self-signed certificate for smileinspector.local: {path}")
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with tempfile.TemporaryDirectory() as folder:
        config, key, cert = (os.path.join(folder, name) for name in ('openssl.cnf', 'key.pem', 'cert.pem'))
        with open(config, 'w') as file:
            file.write(CERT_CONFIG)
        made = subprocess.run([openssl, 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-sha256', '-days', '825',
                               '-config', config, '-keyout', key, '-out', cert], capture_output=True, text=True)
        if made.returncode != 0:
            sys.exit(f"openssl could not make the certificate: {made.stderr.strip()}")
        # written aside and moved in whole: a run cut short leaves no broken file to be taken for a certificate
        partial = path + '.partial'
        with os.fdopen(os.open(partial, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), 'w') as pem:
            for part in (key, cert):
                with open(part) as file:
                    pem.write(file.read())
        os.replace(partial, path)


if __name__ == '__main__':
    parser = ArgumentParser()
    parser.add_argument('-H', '--host', default='smileinspector.local', help='Server host')
    parser.add_argument('-P', '--port', default='4443', help='Server port', type=int)
    parser.add_argument('-C', '--cert',
                        help='SSL certificate and its unencrypted key in one PEM file. Without it the one in '
                             f'{DEFAULT_CERT} is used, made on the first run and again when it expires')
    parsed_args = parser.parse_args()
    if parsed_args.cert is None:
        parsed_args.cert = DEFAULT_CERT
        if not os.path.exists(DEFAULT_CERT) or expires_soon(DEFAULT_CERT):
            make_certificate(DEFAULT_CERT)
    elif not os.path.exists(parsed_args.cert):
        sys.exit(f"No certificate at '{parsed_args.cert}'")

    server_address = (parsed_args.host, parsed_args.port)
    server_class = ThreadingServer

    print(
        f"Serving HTTP on {server_address[0]} port {server_address[1]} "
        f"(https://{server_address[0]}:{server_address[1]}/) ..."
    )

    httpd = server_class(server_address, MyHTTPRequestHandler)
    sslctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    sslctx.check_hostname = False # If set to True, only the hostname that matches the certificate will be accepted
    sslctx.load_cert_chain(certfile=parsed_args.cert, keyfile=parsed_args.cert)

    httpd.socket = sslctx.wrap_socket(httpd.socket, server_side=True)
    httpd.serve_forever()

