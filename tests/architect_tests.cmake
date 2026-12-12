cmake_minimum_required(VERSION 3.25)
# Independent regression tests for the architect's 2026-12-12 decisions.
# Negative cases require the actual diagnostic, not just a nonzero process exit.
file(MAKE_DIRECTORY "${WORK_DIR}")
set_property(GLOBAL PROPERTY case_count 0)
set_property(GLOBAL PROPERTY failure_count 0)
function(record name problem)
    get_property(total GLOBAL PROPERTY case_count)
    math(EXPR total "${total}+1")
    set_property(GLOBAL PROPERTY case_count ${total})
    if(NOT "${problem}" STREQUAL "")
        get_property(failed GLOBAL PROPERTY failure_count)
        math(EXPR failed "${failed}+1")
        set_property(GLOBAL PROPERTY failure_count ${failed})
        message(STATUS "FAIL ${name}: ${problem}")
    else()
        message(STATUS "PASS ${name}")
    endif()
endfunction()
function(check_case group name source expected_error expected_stdout expected_rc compile_only)
    if(NOT "${GROUP}" STREQUAL "${group}")
        return()
    endif()
    set(src "${WORK_DIR}/${name}.eye")
    set(out "${WORK_DIR}/${name}.eyeb")
    file(WRITE "${src}" "${source}")
    file(REMOVE "${out}")
    execute_process(COMMAND "${EYECC}" "${src}" -o "${out}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE err TIMEOUT 20)
    if(NOT "${expected_error}" STREQUAL "0")
        if(expected_error EQUAL 400)
            set(kind CompileSyntax)
        else()
            set(kind CompileType)
        endif()
        string(FIND "${err}" "${kind} (${expected_error})" pos)
        string(FIND "${err}" "${name}.eye:" loc)
        if(NOT "${rc}" STREQUAL "3" OR pos EQUAL -1 OR loc EQUAL -1 OR EXISTS "${out}" OR NOT "${stdout}" STREQUAL "")
            record("${name}" "expected exit=3, ${kind} (${expected_error}), source location and no output file; got exit=${rc}, stderr=[${err}]")
        else()
            record("${name}" "")
        endif()
        return()
    endif()
    if(NOT "${rc}" STREQUAL "0" OR NOT EXISTS "${out}" OR NOT "${err}" STREQUAL "" OR NOT "${stdout}" STREQUAL "")
        record("${name}" "compile failed: exit=${rc}, stderr=[${err}]")
        return()
    endif()
    execute_process(COMMAND "${EYEVM}" check "${out}"
        RESULT_VARIABLE rc ERROR_VARIABLE err OUTPUT_QUIET TIMEOUT 20)
    if(NOT "${rc}" STREQUAL "0" OR NOT "${err}" STREQUAL "")
        record("${name}" "loader failed: exit=${rc}, stderr=[${err}]")
        return()
    endif()
    if(compile_only)
        record("${name}" "")
        return()
    endif()
    execute_process(COMMAND "${EYEVM}" run "${out}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE stdout ERROR_VARIABLE err TIMEOUT 20)
    if(NOT "${rc}" STREQUAL "${expected_rc}" OR NOT "${stdout}" STREQUAL "${expected_stdout}" OR NOT "${err}" STREQUAL "")
        record("${name}" "VM: expected exit=${expected_rc}, stdout=[${expected_stdout}]; got exit=${rc}, stdout=[${stdout}], stderr=[${err}]")
    else()
        record("${name}" "")
    endif()
endfunction()

check_case(const scalar_reassign [==[func main(): int {
const int n = 1; n = 2;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const array_rebind [==[func main(): int {
array<int, 1> a = {1}; const array<int, 1> b = a; b = a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const direct_index [==[func main(): int {
const array<int, 1> a = {1}; a[0] = 2;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const nested_index [==[func main(): int {
array<int, 1> row = {1};
const array<array<int, 1>, 1> b = {row};
b[0][0] = 42;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const parenthesized_index [==[func main(): int {
array<int, 1> row = {1};
const array<array<int, 1>, 1> b = {row};
(b[0])[0] = 42;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const nested_reference_rebind [==[func main(): int {
array<int, 1> row = {1};
const array<array<int, 1>, 1> b = {row};
b[0] = row;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const three_levels [==[func main(): int {
array<int, 1> r = {1}; array<array<int, 1>, 1> m = {r}; const array<array<array<int, 1>, 1>, 1> b = {m}; b[0][0][0] = 42;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const object_field [==[object P { int x; }
func main(): int {
const P b = {1}; b.x = 2;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const object_rebind [==[object P { int x; }
func main(): int {
P a = {1}; const P b = a; b = a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const array_of_object_field [==[object P { int x; }
func main(): int {
P p = {1}; const array<P, 1> b = {p}; b[0].x = 2;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const deep_mixed_path [==[object P { int x; }
func main(): int {
P p = {1}; array<P, 1> r = {p}; const array<array<P, 1>, 1> b = {r}; b[0][0].x = 2;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(const array_read [==[func main(): int {
array<int, 1> a = {1}; const array<int, 1> b = a; print(b[0]); free(a);
return 0;
}
]==] 0 [==[1]==] 0 FALSE)
check_case(const nested_read_and_independent_alias [==[func main(): int {
array<int, 1> row = {1};
array<array<int, 1>, 1> outer = {row};
const array<array<int, 1>, 1> b = outer;
row[0] = 42; print(b[0][0]); free(outer); free(row);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(const mutable_alias_before_const [==[func main(): int {
array<int, 2> a = {1, 2}; const array<int, 2> b = a; a[0] = 42; print(b[0]); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(const object_alias [==[object P { int x; }
func main(): int {
P a = {1}; const P b = a; a.x = 42; print(b.x); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(const mutable_mixed_path [==[object P { int x; }
func main(): int {
P p = {1}; array<P, 1> a = {p}; a[0].x = 42; print(p.x); free(a); free(p);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(const shadow_mutable [==[func main(): int {
const int x = 1; { int x = 2; x = 3; print(x); } print(x);
return 0;
}
]==] 0 [==[31]==] 0 FALSE)
check_case(const shadow_const [==[func main(): int {
int x = 1; { const int x = 2; x = 3; }
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return empty_nonvoid [==[func f(): int {}
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return main_no_return [==[func main(): int {}]==] 401 [==[]==] 0 FALSE)
check_case(return missing_else [==[func f(bool b): int { if (b) { return 1; } }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return else_falls_through [==[func f(bool b): int { if (b) { return 1; } else { print(2); } }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return nested_partial [==[func f(bool a, bool b): int { if (a) { if (b) { return 1; } } else { return 2; } }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return loop_may_skip [==[func f(bool b): int { while (b) { return 1; } }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return array_missing_return [==[func f(): array<int, 1> {}
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return object_missing_return [==[object P { int x; }
func f(): P {}
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return bool_missing_return [==[func f(): bool {}
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return char_missing_return [==[func f(): char {}
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return bare_nonvoid [==[func f(): int { return; }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return void_value [==[func f(): void { return 1; }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(return both_branches [==[func f(bool b): int { if (b) { return 1; } else { return 2; } }
func main(): int {
print(f(true)); print(f(false));
return 0;
}
]==] 0 [==[12]==] 0 FALSE)
check_case(return after_if [==[func f(bool b): int { if (b) { return 1; } return 2; }
func main(): int {
print(f(true)); print(f(false));
return 0;
}
]==] 0 [==[12]==] 0 FALSE)
check_case(return after_loop [==[func f(bool b): int { while (b) { return 1; } return 2; }
func main(): int {
print(f(true)); print(f(false));
return 0;
}
]==] 0 [==[12]==] 0 FALSE)
check_case(return nested_all_paths [==[func f(bool a, bool b): int { if (a) { if (b) { return 1; } else { return 2; } } else { return 3; } }
func main(): int {
print(f(true,true)); print(f(true,false)); print(f(false,true));
return 0;
}
]==] 0 [==[123]==] 0 FALSE)
check_case(return block_return [==[func f(): int { { return 7; } }
func main(): int {
print(f());
return 0;
}
]==] 0 [==[7]==] 0 FALSE)
check_case(return void_fallthrough [==[func f(): void { print(1); }
func main(): int {
f(); print(2);
return 0;
}
]==] 0 [==[12]==] 0 FALSE)
check_case(return void_bare [==[func f(): void { return; }
func main(): int {
f(); print(2);
return 0;
}
]==] 0 [==[2]==] 0 FALSE)
check_case(return array_return [==[func f(array<int,1> a): array<int,1> { return a; }
func main(): int {
array<int,1> a={7}; array<int,1> b=f(a); print(b[0]); free(a);
return 0;
}
]==] 0 [==[7]==] 0 FALSE)
check_case(return object_return [==[object P { int x; }
func f(P p): P { return p; }
func main(): int {
P p={7}; P q=f(p); print(q.x); free(p);
return 0;
}
]==] 0 [==[7]==] 0 FALSE)
check_case(return constant_true_if [==[func f(): int { if (true) { return 7; } }
func main(): int { print(f()); return 0; }]==] 0 [==[7]==] 0 FALSE)
check_case(return constant_false_if [==[func f(): int { if (false) { return 7; } }
func main(): int { return 0; }]==] 401 [==[]==] 0 FALSE)
check_case(return constant_true_loop [==[func f(): int { while (true) { return 7; } }
func main(): int { print(f()); return 0; }]==] 0 [==[7]==] 0 FALSE)
check_case(return infinite_loop_no_fallthrough [==[func f(): int { while (true) {} }
func main(): int { return 0; }]==] 0 [==[]==] 0 TRUE)
check_case(return constant_false_loop [==[func f(): int { while (false) { return 7; } }
func main(): int { return 0; }]==] 401 [==[]==] 0 FALSE)
check_case(return explicit_main_exit [==[func main(): int { return 7; }]==] 0 [==[]==] 7 FALSE)
check_case(globals array [==[array<int, 1> a;
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(globals array_init [==[array<int, 1> a = {1};
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(globals const_array [==[const array<int, 1> a = {1};
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(globals object [==[object P { int x; }
P p = {1};
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(globals const_object [==[object P { int x; }
const P p = {1};
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(globals scalars_and_string [==[int n=3; bool b=true; char c='X'; const string s="S";
func main(): int {
n=n+1; print(n); print(b); print(c); print(s);
return 0;
}
]==] 0 [==[4trueXS]==] 0 FALSE)
check_case(fields array [==[object P { array<int, 1> a; }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(fields object [==[object Q { int x; } object P { Q q; }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(fields string [==[object P { string s; }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(fields void [==[object P { void x; }
func main(): int {

return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(fields scalar_fields [==[object P { int x; bool b; char c; }
func main(): int {
P p={1,true,'X'}; p.x=2; print(p.x); print(p.b); print(p.c); free(p);
return 0;
}
]==] 0 [==[2trueX]==] 0 FALSE)
check_case(fields empty_object [==[object P {}
func main(): int {
P p={}; free(p); print(1);
return 0;
}
]==] 0 [==[1]==] 0 FALSE)
check_case(alias array_init [==[func main(): int {
array<int, 1> a = {1}; array<int, 1> b=a; b[0]=42; print(a[0]); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(alias array_assign [==[func main(): int {
array<int, 1> a = {1}; array<int, 1> b={2}; free(b); b=a; b[0]=42; print(a[0]); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(alias object_init [==[object P { int x; }
func main(): int {
P a={1}; P b=a; b.x=42; print(a.x); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(alias object_assign [==[object P { int x; }
func main(): int {
P a={1}; P b={2}; free(b); b=a; b.x=42; print(a.x); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(alias array_parameter [==[func set(array<int,1> a): void { a[0]=42; }
func main(): int {
array<int,1> a={1}; set(a); print(a[0]); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(alias object_parameter [==[object P { int x; }
func set(P p): void { p.x=42; }
func main(): int {
P p={1}; set(p); print(p.x); free(p);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(alias array_result [==[func same(array<int,1> a): array<int,1> { return a; }
func main(): int {
array<int,1> a={1}; array<int,1> b=same(a); b[0]=42; print(a[0]); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(alias object_result [==[object P { int x; }
func same(P p): P { return p; }
func main(): int {
P a={1}; P b=same(a); b.x=42; print(a.x); free(a);
return 0;
}
]==] 0 [==[42]==] 0 FALSE)
check_case(length zero [==[func main(): int {
array<int, 0> a; free(a);
return 0;
}
]==] 0 [==[]==] 0 FALSE)
check_case(length one [==[func main(): int {
array<int, 1> a={1}; print(a[0]); free(a);
return 0;
}
]==] 0 [==[1]==] 0 FALSE)
check_case(length limit_999999 [==[func main(): int {
array<int, 999999> a;
return 0;
}
]==] 0 [==[]==] 0 TRUE)
check_case(length limit_1000000 [==[func main(): int {
array<int, 1000000> a;
return 0;
}
]==] 0 [==[]==] 0 TRUE)
check_case(length max_runtime [==[func main(): int {
array<int,1000000> a; a[999999]=42; print(a[999999]); free(a); return 0;
}]==] 0 [==[42]==] 0 FALSE)
check_case(length negative [==[func main(): int {
array<int, -1> a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(length over [==[func main(): int {
array<int, 1000001> a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(length huge [==[func main(): int {
array<int, 9223372036854775807> a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(length constant_limit [==[func main(): int {
const int N=1000000; array<int,N> a;
return 0;
}
]==] 0 [==[]==] 0 TRUE)
check_case(length constant_over [==[func main(): int {
const int N=1000001; array<int,N> a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(length folded_limit [==[func main(): int {
array<int,(999999+1)> a;
return 0;
}
]==] 0 [==[]==] 0 TRUE)
check_case(length folded_over [==[func main(): int {
array<int,(1000000+1)> a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(length nested_over [==[func main(): int {
array<array<int,1000001>,1> a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(length dynamic [==[func main(): int {
int n=1; array<int,n> a;
return 0;
}
]==] 401 [==[]==] 0 FALSE)
check_case(length expr_arithmetic_unparenthesized [==[func main(): int { array<int,1+2> a={1,2,3}; print(a[2]); free(a); return 0; }
]==] 0 [==[3]==] 0 FALSE)
check_case(length expr_precedence [==[func main(): int { array<int,1+2*3> a; a[6]=42; print(a[6]); free(a); return 0; }
]==] 0 [==[42]==] 0 FALSE)
check_case(length expr_left_associative [==[func main(): int { array<int,8-3-2> a={1,2,3}; print(a[2]); free(a); return 0; }
]==] 0 [==[3]==] 0 FALSE)
check_case(length expr_mixed_parentheses [==[func main(): int { array<int,(2+3)*2-1> a; a[8]=42; print(a[8]); free(a); return 0; }
]==] 0 [==[42]==] 0 FALSE)
check_case(length expr_unary_precedence [==[func main(): int { array<int,-1+4> a={1,2,3}; print(a[2]); free(a); return 0; }
]==] 0 [==[3]==] 0 FALSE)
check_case(length expr_double_negative [==[func main(): int { array<int,-(-2)> a={1,2}; print(a[1]); free(a); return 0; }
]==] 0 [==[2]==] 0 FALSE)
check_case(length expr_division_remainder [==[func main(): int { array<int,12/3%3> a={7}; print(a[0]); free(a); return 0; }
]==] 0 [==[7]==] 0 FALSE)
check_case(length expr_local_const_arithmetic [==[func main(): int { const int N=2; array<int,N*2+1> a; a[4]=42; print(a[4]); free(a); return 0; }
]==] 0 [==[42]==] 0 FALSE)
check_case(length expr_global_const_signature [==[const int N=2; func f(array<int,N+1> a): array<int,1+N> { return a; } func main(): int { array<int,N+1> a={1,2,3}; array<int,3> b=f(a); print(b[2]); free(a); return 0; }
]==] 0 [==[3]==] 0 FALSE)
check_case(length expr_nested_arithmetic [==[func main(): int { array<int,1+1> a={1,2}; array<array<int,1+1>,2-1> b={a}; print(b[0][1]); free(b); free(a); return 0; }
]==] 0 [==[2]==] 0 FALSE)
check_case(length expr_char_expression [==[func main(): int { array<int,'B'-'A'+1> a={1,2}; print(a[1]); free(a); return 0; }
]==] 0 [==[2]==] 0 FALSE)
check_case(length expr_max_arithmetic_runtime [==[func main(): int { array<int,999999+1> a; a[999999]=42; print(a[999999]); free(a); return 0; }
]==] 0 [==[42]==] 0 FALSE)
check_case(length expr_over_arithmetic [==[func main(): int { array<int,1000000+1> a; return 0; }
]==] 401 [==[]==] 0 FALSE)
check_case(length expr_negative_arithmetic [==[func main(): int { array<int,1-2> a; return 0; }
]==] 401 [==[]==] 0 FALSE)
check_case(length expr_dynamic_arithmetic [==[func main(): int { int n=2; array<int,n+1> a; return 0; }
]==] 401 [==[]==] 0 FALSE)
check_case(length expr_div_zero [==[func main(): int { array<int,1/0> a; return 0; }
]==] 401 [==[]==] 0 FALSE)
check_case(length expr_bool_parenthesized_gt [==[func main(): int { array<int,(2>1)> a; return 0; }
]==] 401 [==[]==] 0 FALSE)
check_case(length expr_bool_unparenthesized_le [==[func main(): int { array<int,1<=2> a; return 0; }
]==] 401 [==[]==] 0 FALSE)
check_case(length expr_missing_rhs [==[func main(): int { array<int,1+> a; return 0; }
]==] 400 [==[]==] 0 FALSE)
check_case(length expr_missing_closing_gt [==[func main(): int { array<int,1+2 a; return 0; }
]==] 400 [==[]==] 0 FALSE)
check_case(length expr_gt_outside_type [==[func main(): int { array<int,1+2> a; if (3>2) { print(42); } free(a); return 0; }
]==] 0 [==[42]==] 0 FALSE)
check_case(grammar c_main [==[int main() { return 0; }]==] 400 [==[]==] 0 FALSE)
check_case(grammar c_function [==[int f() { return 1; }
func main(): int {
print(f());
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar c_void [==[void f() {}
func main(): int {

return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar c_array_result [==[array<int,1> f(array<int,1> a) { return a; }
func main(): int {

return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_and_const [==[func main(): int {
print(1 & 2);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_and_dynamic [==[func main(): int {
int a=1; int b=2; print(a & b);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_or_const [==[func main(): int {
print(1 | 2);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_or_dynamic [==[func main(): int {
int a=1; int b=2; print(a | b);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_xor_const [==[func main(): int {
print(1 ^ 2);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_xor_dynamic [==[func main(): int {
int a=1; int b=2; print(a ^ b);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_not_const [==[func main(): int {
print(~1);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar bitwise_not_dynamic [==[func main(): int {
int a=1; print(~a);
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar trailing_array [==[func main(): int {
array<int,2> a={1,2,};
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar trailing_object [==[object P { int x; }
func main(): int {
P p={1,};
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar trailing_call [==[func f(int x): int { return x; }
func main(): int {
print(f(1,));
return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar trailing_params [==[func f(int x,): int { return x; }
func main(): int {

return 0;
}
]==] 400 [==[]==] 0 FALSE)
check_case(grammar logical [==[func main(): int {
bool a=true; bool b=false; print(a&&b); print(a||b); print(!b);
return 0;
}
]==] 0 [==[falsetruetrue]==] 0 FALSE)
check_case(grammar eager_logic [==[int n=0; func mark(): bool { n=n+1; return true; }
func main(): int {
print(false&&mark()); print(true||mark()); print(n);
return 0;
}
]==] 0 [==[falsetrue2]==] 0 FALSE)
check_case(grammar arithmetic [==[func main(): int {
print((5-2)*4/2%5); print(-1); print(2<=3); print(3!=4);
return 0;
}
]==] 0 [==[1-1truetrue]==] 0 FALSE)
check_case(grammar ordinary_initializer [==[func main(): int {
array<int,2> a={1,2}; print(a[0]); print(a[1]); free(a);
return 0;
}
]==] 0 [==[12]==] 0 FALSE)
check_case(grammar operators_in_strings_comments [==[func main(): int {
// & | ^ ~
/* & | ^ ~ */
print("&|^~");
return 0;
}
]==] 0 [==[&|^~]==] 0 FALSE)

get_property(total GLOBAL PROPERTY case_count)
get_property(failed GLOBAL PROPERTY failure_count)
math(EXPR passed "${total}-${failed}")
message(STATUS "${GROUP}: ${passed}/${total} passed")
if(total EQUAL 0 OR failed GREATER 0)
    message(FATAL_ERROR "${GROUP}: regression suite failed (${failed}/${total})")
endif()
