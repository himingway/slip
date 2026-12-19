#include "../test_support.hpp"

namespace {
std::string shape(const slip::ExprPtr& expr) {
    if (!expr) return "_";
    return std::visit(slip::Overloaded{
        [](const slip::Identifier& n) { return n.name; },
        [](const slip::Literal& n) { return n.text; },
        [](const slip::Binary& n) { return n.op + '(' + shape(n.left) + ',' + shape(n.right) + ')'; },
        [](const slip::Unary& n) { return n.op + '(' + shape(n.operand) + ')'; },
        [](const slip::Ternary& n) { return "?(" + shape(n.condition) + ',' + shape(n.yes) + ',' + shape(n.no) + ')'; },
        [](const slip::Select& n) { return "select(" + shape(n.base) + ',' + shape(n.first) + ',' + shape(n.last) + ')'; },
        [](const slip::Paren& n) { return shape(n.value); },
        [](const auto&) -> std::string { throw std::runtime_error("Unexpected AST kind"); }
    }, expr->node);
}
void tree(std::string_view source, std::string_view expected) {
    auto ast = slip::parse_expression(source);
    CHECK(shape(ast) == expected);
    CHECK(shape(slip::parse_expression(slip::to_sv(ast))) == expected);
}
}

TEST_CASE(precedence_multiplication) {
    tree("a+b*c", "+(a,*(b,c))");
    tree("a*b+c", "+(*(a,b),c)");
}
TEST_CASE(precedence_shift_addition) {
    tree("a+b<<c*d", "<<(+(a,b),*(c,d))");
    tree("a<<b+c", "<<(a,+(b,c))");
}
TEST_CASE(precedence_relation_equality) {
    tree("a==b<c", "==(a,<(b,c))");
    tree("a<b==c", "==(<(a,b),c)");
}
TEST_CASE(precedence_bitwise_logical) {
    tree("a|b^c&d", "|(a,^(b,&(c,d)))");
    tree("a||b&&c", "||(a,&&(b,c))");
    tree("a&b==c", "&(a,==(b,c))");
}
TEST_CASE(precedence_unary_power) {
    tree("-a**b", "**(-(a),b)");
    tree("a**b*c", "*(**(a,b),c)");
}
TEST_CASE(associativity_subtraction_division_power) {
    tree("a-b-c", "-(-(a,b),c)");
    tree("a/b/c", "/(/(a,b),c)");
    tree("a**b**c", "**(**(a,b),c)");
}
TEST_CASE(associativity_ternary) {
    tree("a?b:c?d:e", "?(a,b,?(c,d,e))");
    tree("a?b?c:d:e", "?(a,?(b,c,d),e)");
    tree("a||b?c:d", "?(||(a,b),c,d)");
}
TEST_CASE(parentheses_override_precedence) {
    tree("(a+b)*c", "*(+(a,b),c)");
    tree("a-(b-c)", "-(a,-(b,c))");
}
TEST_CASE(postfix_binds_before_unary) {
    tree("~a[i+1]", "~(select(a,+(i,1),_))");
    tree("a[7:0]+b[3]", "+(select(a,7,0),select(b,3,_))");
}
TEST_CASE(concatenation_replication_cast_nodes) {
    const auto concat = slip::parse_expression("{a,b[0]}");
    CHECK(std::get<slip::Concat>(concat->node).parts.size() == 2);
    const auto repeat = slip::parse_expression("{4{a}}");
    CHECK(std::get<slip::Literal>(std::get<slip::Repeat>(repeat->node).count->node).text == "4");
    const auto cast = slip::parse_expression("8'(a+b)");
    CHECK(std::get<slip::Cast>(cast->node).type == "8'");
}
TEST_CASE(four_state_literals_and_longest_operators) {
    for (auto value : {"8'hxF", "4'b10?z", "'0", "'1"})
        CHECK(std::get<slip::Literal>(slip::parse_expression(value)->node).text == value);
    tree("a===b", "===(a,b)");
    tree("a!==b", "!==(a,b)");
    tree("a<<<b", "<<<(a,b)");
    tree("a>>>b", ">>>(a,b)");
}
TEST_CASE(nested_comments_and_template_identifiers) {
    auto unit = slip::parse("/* a /* b */ c */ module m { `for (`i=0;`i<2;`i=`i+1) { logic a_`i; } }");
    CHECK(unit.modules.size() == 1);
    const auto& loop = std::get<slip::For>(unit.modules[0].body[0].node);
    CHECK(loop.meta);
    CHECK(std::get<slip::SignalDecl>(loop.body[0].node).name == "a_`i");
}
TEST_CASE(expression_rejects_trailing_tokens) {
    test::error([] { slip::parse_expression("a b", "expr.slip"); }, "E_PARSE", "trailing");
    test::error([] { slip::parse_expression("{}", "expr.slip"); }, "E_PARSE", "empty concatenation");
}
TEST_CASE(meta_identifier_roundtrips_through_to_sv_and_rejects_calls) {
    auto ast = slip::parse_expression("`module");
    CHECK(slip::to_sv(ast) == "`module");
    auto reparsed = slip::parse_expression(slip::to_sv(ast));
    CHECK(slip::to_sv(reparsed) == "`module");
    auto id = std::get<slip::Identifier>(reparsed->node);
    CHECK(id.meta);
    CHECK(id.name == "module");

    auto loop_var = slip::parse_expression("`i");
    CHECK(slip::to_sv(loop_var) == "`i");
    CHECK(slip::to_sv(slip::parse_expression(slip::to_sv(loop_var))) == "`i");

    test::error([] { slip::parse_expression("`f(1)", "expr.slip"); }, "E_PARSE", "function call requires an identifier");
}
TEST_CASE(typedef_and_signal_arrays_parse_without_dropping_dimensions) {
    const auto sv = test::module(R"(
typedef logic [3:0] nib_t;
typedef logic [7:0] arr4_t [0:3];
module m(a, b, y, z) {
    input arr4_t a;
    output arr4_t y;
    input nib_t [1:0] b;
    output nib_t [1:0] z;
    mem [0:3];
    assign y = a;
    assign mem[0] = b[0][0];
    assign z = {b[1], b[0] ^ {3'b0, mem[0]}};
}
)", "m", true);
    test::contains(sv, "typedef logic [7:0] arr4_t [0:3];");
    test::contains(sv, "input nib_t [1:0] b;");
    test::contains(sv, "logic mem [0:3];");
    test::rejected("module m(a, j, y) { logic a, y; input int j; comb { for (int i = 0; i < 4; j++) { y = a; } } }", "E_PARSE", "step variable");
}

TEST_CASE(lexer_meta_token_requires_adjacency_and_supports_else_if) {
    auto unit = slip::parse("module m { `if (1) { logic a; } `else `if (0) { logic b; } `else { logic c; } }");
    CHECK(unit.modules.size() == 1);
    const auto& outer = std::get<slip::If>(unit.modules[0].body[0].node);
    CHECK(outer.meta);
    CHECK(outer.no.size() == 1);
    const auto& chained = std::get<slip::If>(outer.no[0].node);
    CHECK(chained.meta);
    CHECK(chained.no.size() == 1);

    auto expr = slip::parse_expression("a + `i");
    CHECK(shape(expr) == "+(a,i)");
}

TEST_CASE(xnor_and_unary_reduction_operators_parse_and_roundtrip) {
    tree("a~^b", "~^(a,b)");
    tree("a^~b", "^~(a,b)");
    tree("~&a", "~&(a)");
    tree("~|a", "~|(a)");
    tree("~^a", "~^(a)");
    tree("^~a", "^~(a)");
}

TEST_CASE(unpacked_size_array_and_signed_type_param_and_duplicate_return) {
    auto unit = slip::parse(R"(
module sub #(param type T = logic [7:0])(a) { input T a; }
module m(a) {
    input logic [7:0] a;
    logic [7:0] mem [4];
    sub #(.T(signed [7:0])) u { .a };
}
)");
    CHECK(unit.modules.size() == 2);
    const auto& decl = std::get<slip::SignalDecl>(unit.modules[1].body[1].node);
    // The first unpacked dimension lands in array_first/array_last; only
    // additional dimensions go into `dimensions`.
    CHECK(decl.dimensions.empty());
    CHECK(decl.array_first && decl.array_last);
    CHECK(slip::to_sv(decl.array_first) == "0");
    CHECK(slip::to_sv(decl.array_last) == "4 - 1");
    const auto& multi = slip::parse("module m2 { logic mem [4][2]; }");
    const auto& decl2 = std::get<slip::SignalDecl>(multi.modules[0].body[0].node);
    CHECK(decl2.dimensions.size() == 1);
    CHECK(slip::to_sv(decl2.dimensions[0].first) == "0");
    CHECK(slip::to_sv(decl2.dimensions[0].second) == "2 - 1");
    const auto& inst = std::get<slip::Instance>(unit.modules[1].body[2].node);
    CHECK(inst.parameters.size() == 1);
    CHECK(slip::to_sv(inst.parameters[0].value) == "signed [7:0]");

    test::error([] {
        slip::parse("defun bad(s):\n    return s\n    return s\n");
    }, "E_FUNCTION", "single return");
}
