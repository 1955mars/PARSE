"""Run the gateway: `python -m parse_gateway` or `parse-gateway` (host/port via PARSE_GATEWAY_HOST/PORT)."""
import os

import uvicorn


def main() -> None:
    uvicorn.run("parse_gateway.app:app",
                host=os.environ.get("PARSE_GATEWAY_HOST", "127.0.0.1"),
                port=int(os.environ.get("PARSE_GATEWAY_PORT", "8000")))


if __name__ == "__main__":
    main()
