extends SceneTree

const SUITE_DIRECTORY := "res://tests/runtime"

class TestLogger extends Logger:
	var errors: Array[String] = []
	var _mutex := Mutex.new()

	func _log_error(function: String, file: String, line: int, code: String, rationale: String,
			_editor_notify: bool, error_type: int, _backtraces: Array[ScriptBacktrace]) -> void:
		if error_type != ERROR_TYPE_SCRIPT and error_type != ERROR_TYPE_SHADER:
			return
		_mutex.lock()
		errors.append("%s:%d %s(): %s %s" % [file, line, function, code, rationale])
		_mutex.unlock()

var _suite_name := ""
var _case_name := ""
var _case_checks := 0
var _case_failed := false
var _cases_passed := 0
var _cases_failed := 0
var _checks := 0
var _configuration_errors := 0
var _case_names := {}


func _initialize() -> void:
	_run_suites.call_deferred()


func _run_suites() -> void:
	var logger := TestLogger.new()
	OS.add_logger(logger)
	var suites := DirAccess.get_files_at(SUITE_DIRECTORY)
	var filters := OS.get_cmdline_user_args()
	var found := {}
	var executed := 0
	for file in suites:
		if not file.begins_with("test_") or not file.ends_with(".gd"):
			continue
		var suite_name := file.get_basename().trim_prefix("test_")
		if not filters.is_empty() and not filters.has(suite_name):
			continue
		found[suite_name] = true
		_suite_name = suite_name
		_case_names.clear()
		var script := load(SUITE_DIRECTORY.path_join(file)) as GDScript
		if script == null or not script.can_instantiate():
			_runner_error("Unable to load suite")
			continue
		var suite: Object = script.new()
		if not suite.has_method(&"run"):
			_runner_error("Suite must define run(tests)")
			continue
		var previous_passed := _cases_passed
		var previous_failed := _cases_failed
		executed += 1
		await suite.run(self)
		if not _case_name.is_empty():
			_runner_error("Suite left a case open")
			end_case()
		if previous_passed == _cases_passed and previous_failed == _cases_failed:
			_runner_error("Suite finished without testing any cases")
		print("SUITE %s passed=%d failed=%d" % [
			_suite_name, _cases_passed - previous_passed, _cases_failed - previous_failed])
		await process_frame
	OS.remove_logger(logger)
	_suite_name = "runtime"
	for filter: String in filters:
		if not found.has(filter):
			_runner_error("Unknown suite: " + filter)
	for error: String in logger.errors:
		_runner_error("Engine error: " + error)
	if executed == 0:
		_runner_error("No matching runtime suites")
	print("CRIMSON_TESTS cases=%d passed=%d failed=%d assertions=%d suite_errors=%d suites=%d" % [
		_cases_passed + _cases_failed, _cases_passed, _cases_failed, _checks, _configuration_errors, executed])
	quit(0 if _cases_failed == 0 and _configuration_errors == 0 else 1)


func run_case(label: String, body: Callable) -> void:
	begin_case(label)
	body.call()
	end_case()


func begin_case(label: String) -> void:
	if not _case_name.is_empty():
		_runner_error("Case opened while another case was running")
		end_case()
	if label.is_empty():
		_runner_error("Case has no name")
		label = "<unnamed>"
	_case_failed = _case_names.has(label)
	if _case_failed:
		_runner_error("Duplicate case: " + label)
	_case_names[label] = true
	_case_name = label
	_case_checks = 0


func check(condition: bool, description: String) -> void:
	if _case_name.is_empty():
		_runner_error("Assertion outside a named case: " + description)
		return
	_case_checks += 1
	_checks += 1
	if not condition:
		_case_failed = true
		printerr("FAIL %s / %s / %s" % [_suite_name, _case_name, description])


func end_case() -> void:
	if _case_name.is_empty():
		_runner_error("No case to close")
		return
	if _case_checks == 0:
		_case_failed = true
		_runner_error("Case ended without an assertion: " + _case_name)
	if _case_failed:
		_cases_failed += 1
	else:
		_cases_passed += 1
	_case_name = ""


func _runner_error(description: String) -> void:
	_configuration_errors += 1
	printerr("TEST RUNNER %s / %s" % [_suite_name, description])
