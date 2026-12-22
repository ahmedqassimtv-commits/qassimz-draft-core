# Hybrid plug-ins: a scripted front-end over a native back-end

The pattern Adobe uses for its modern extensibility: the interface an author writes is scripted and declarative, and
the work that touches pixels, files or the operating system happens in a native module beside it. The front-end gets
to be quick to write and easy to change; the back-end keeps the speed and the access.

**Licence:** the pattern itself is not a licensed artefact; any specific implementation of it would be.

**Our decision.** The pattern is the right direction for third-party effects *later*: a third-party author should be
able to describe a panel without linking our engine, and a native module should do the rendering. It is not what we
build now. There is no JavaScript runtime in the program, and adding one to host effect panels would put a second
execution environment inside a program that currently has exactly one, with its own update, security and crash
surface to carry. The engine's own effect contract (a folder, a manifest, a two-pass C++ interface) is what exists
today.

**What would change the decision.** A second effect that genuinely needs a custom panel, and an owner decision that
the panel is worth a runtime. Until then this page records the direction and the reason it is not taken.
