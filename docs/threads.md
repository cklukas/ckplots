# Threads

An object belongs to one thread at a time, as with the containers of the
standard library. Different threads can build and draw different figures at the
same time:

```cpp
std::vector<std::string> pictures(4);
std::vector<std::thread> workers;
for (std::size_t i = 0; i < pictures.size(); ++i)
    workers.emplace_back([&pictures, i] {
        cplot::Figure figure;  // each thread builds its own
        figure.axes().bar({"a", "b"}, {1.0, 2.0 + static_cast<double>(i)});
        pictures[i] = figure.to_svg();
    });
for (std::thread& worker : workers) worker.join();
```

- **Build** or change a figure in one thread.
- **Draw** it from as many threads as you like. `build_scene`, `to_svg`,
  `save_svg` and `resolve_axis_domains` do not change the figure, and every call
  gives the same bytes.

`cdiagram::render`, `cdiagram::check` and `SvgRenderer::render` can be called
from any thread too. An object given to them in the options, such as the list
of diagnostics, belongs to that call.

## What all threads share

A few settings belong to the whole process:

- themes and scales added by name: `register_theme`, `register_scale`;
- diagram types added with `cdiagram::register_diagram_type`;
- the font and picture functions of the SVG writer: `set_svg_font_embedder`,
  `set_svg_pixel_encoder`.

They are guarded by locks, so changing them while another thread draws is safe.
But it is not useful: a figure looks a name up when it is drawn, so some
pictures would use the old meaning and some the new one. Register everything at
start-up. The functions you register are called by every thread that draws, at
the same time, and must allow that.

There is no other shared state, and the library starts no threads of its own.
