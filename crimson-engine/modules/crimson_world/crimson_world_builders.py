"""Embed the default Crimson terrain texture resources."""

from pathlib import Path

import methods


def make_ground_texture(target, source, env):
    path = Path(str(source[0]))
    buffer = methods.get_buffer(str(path))
    with methods.generated_wrapper(str(target[0])) as file:
        file.write(
            f"""\
inline constexpr const unsigned char crimson_{path.stem}_png[] = {{
	{methods.format_buffer(buffer, 1)}
}};
"""
        )
