"""Bounded downloads from Observatory's configured providers."""
import urllib.request


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def read(request, limit, timeout):
    request.add_header("Cache-Control", "no-store")
    with urllib.request.build_opener(NoRedirect).open(request, timeout=timeout) as response:
        if response.status != 200:
            raise ValueError(f"HTTP {response.status}")
        data = response.read(limit + 1)
    if len(data) > limit:
        raise ValueError("Oversize response")
    return data
