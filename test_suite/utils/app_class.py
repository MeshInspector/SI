import subprocess
from pathlib import Path

class SiApp:
    def __init__(self, exec_path: str | Path):
        self.exec_path = Path(exec_path)
        if not self.exec_path.exists():
            raise FileNotFoundError(f"Executable not found: {exec_path}")

    def run_scenario(self, scenario_path: str | Path, args=None):
        # The jaw switchers of the dialogs are hidden by default - the button of the quick access panel
        # switches the jaw instead, and it cycles, so a scenario cannot ask it for one jaw in particular.
        # A scenario names the jaw it wants, so the switchers are turned on for it.
        if args is None: args = ['-config.technical.PreloadPlugin.ShowOverlay', 'false',
                                 "-config.technical.Plugins.Autosave.active", "false",
                                 "-config.technical.Plugins.ActiveJaw.switchersInPlugins", "true"]

        args = [str(self.exec_path)] + args + [str(scenario_path)]
        return subprocess.run(args, shell=True)

    def run(self, args):
        args = [str(self.exec_path)] + [str(a) for a in args]
        return subprocess.run(args, shell=True)


class SiCliApp:

    DEFAULT_TIMEOUT = 600

    def __init__(self, exec_path: str | Path):
        self.exec_path = Path(exec_path)
        if not self.exec_path.exists():
            raise FileNotFoundError(f"Executable not found: {exec_path}")

    def run(self, args, timeout: int | None = None):
        """Run the console with `args`; returns CompletedProcess with captured text output."""
        cmd = [str(self.exec_path)] + [str(a) for a in args]
        return subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout if timeout is not None else self.DEFAULT_TIMEOUT,
        )

    def new_case(self, out_dir, case_name, upper_scan=None, lower_scan=None,
                 patient=("Auto", "Test"), doctor=None, extra=(), **kwargs):
        args = ["-new", "--out-dir", out_dir, "--case-name", case_name,
                "--patient-first", patient[0], "--patient-last", patient[1]]
        if doctor:
            args += ["--doctor-first", doctor[0], "--doctor-last", doctor[1]]
        if upper_scan:
            args += ["--upper-scan", upper_scan]
        if lower_scan:
            args += ["--lower-scan", lower_scan]
        return self.run(args + list(extra), **kwargs)

    def open_case(self, case, extra=(), **kwargs):
        return self.run(["-open", "--case", case] + list(extra), **kwargs)

    def reset_case(self, case, extra=(), **kwargs):
        return self.run(["-reset", "--case", case] + list(extra), **kwargs)

    def export_ml(self, case, export_folder, extra=(), **kwargs):
        return self.run(["-save", "--case", case, "--export-folder", export_folder] + list(extra), **kwargs)


def cli_output(process) -> str:
    return (process.stdout or "") + (process.stderr or "")
