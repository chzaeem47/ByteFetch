# Third-party components

ByteFetch uses libcurl, zlib, SQLite, nlohmann/json, cpp-httplib, React, React DOM, scheduler, Vite, Tailwind CSS, Pillow, NumPy, ONNX Runtime and PDFium through pypdfium2.

Bundled frontend React, React DOM and scheduler license notices are in frontend/dist/licenses/. Other libraries are obtained from Ubuntu or PyPI during installation and are subject to their respective licenses.

The background-removal model is U²-Net (https://github.com/xuebinqin/U-2-Net). The installer retrieves the ONNX model from the rembg project's release (https://github.com/danielgatis/rembg/releases/tag/v0.0.0), checks its SHA-256 hash, and stores it locally. The weights are not bundled in ByteFetch. Consult the upstream model and distribution terms for redistribution.

The ByteFetch project license covers original project code, subject to its dependencies' terms.
