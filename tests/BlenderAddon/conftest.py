import os
import sys

sys.path.insert(
    0, os.path.join(os.path.dirname(__file__), "..", "..", "apps", "tools", "BlenderAddon", "io_import_p3d")
)


def pytest_addoption(parser):
    parser.addoption("--dll", default="", help="PoseidonFormats shared library (for tests that load models)")
