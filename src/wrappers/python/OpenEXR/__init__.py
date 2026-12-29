# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) Contributors to the OpenEXR Project.

# The compiled extension lives in OpenEXR._OpenEXR; this package re-exports
# its contents so that "import OpenEXR" behaves as before. The package
# layout exists so that the type stubs (__init__.pyi) and the py.typed
# marker can be distributed per PEP 561.

from . import _OpenEXR
from ._OpenEXR import *  # noqa: F401,F403

# "import *" skips names that begin with an underscore.
from ._OpenEXR import __version__  # noqa: F401

__doc__ = _OpenEXR.__doc__
