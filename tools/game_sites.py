"""Snipperclips binary sites remain empty until a boot log proves a hook is needed."""

GAME_SITES = {
    # ("1.0.0", "93a98177f8bc854f", "symbol_or_site_name", address)
}


class SiteError(Exception):
    """A site table could not be matched to the loaded module."""
