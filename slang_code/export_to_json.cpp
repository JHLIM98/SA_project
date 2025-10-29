#include <iostream>
#include <slang/ast/Compilation.h>
#include <slang/ast/Symbol.h>
#include <slang/ast/Scope.h>

#include <slang/syntax/SyntaxTree.h>
#include <slang/syntax/AllSyntax.h>

#include <slang/ast/statements/MiscStatements.h>
#include <slang/ast/statements/ConditionalStatements.h>

#include <slang/ast/symbols/CompilationUnitSymbols.h>
#include <slang/ast/symbols/InstanceSymbols.h>
#include <slang/ast/symbols/MemberSymbols.h>
#include <slang/ast/symbols/PortSymbols.h>
#include <slang/ast/symbols/ParameterSymbols.h>
#include <slang/ast/symbols/VariableSymbols.h>
#include <slang/ast/types/AllTypes.h>
#include <slang/ast/types/DeclaredType.h>
#include <slang/ast/Scope.h>
#include <slang/ast/expressions/AssignmentExpressions.h>
#include <slang/ast/symbols/BlockSymbols.h>

#include <nlohmann/json.hpp>

#include <fstream>
#include <unordered_set>
#include <optional>
#include <string>

using namespace slang;
using namespace slang::syntax;
using namespace slang::ast;
using json = nlohmann::json;

// -----------------------------
// Small utilities (no new features)
// -----------------------------
static inline std::string trim(std::string s) {
    auto l = s.find_first_not_of(" \t\n\r");
    auto r = s.find_last_not_of(" \t\n\r");
    if (l == std::string::npos) return {};
    return s.substr(l, r - l + 1);
}
// named 포트 매핑만 추출: ".port(expr)" -> {port, expr}
static std::vector<std::pair<std::string, std::string>>
extractNamedPortConns(const std::string& instText) {
    std::vector<std::pair<std::string, std::string>> out;
    if (instText.empty()) return out;

    // 마지막 괄호 쌍(...)의 내부를 잡아온다 (파라미터 #(...) 뒤의 포트리스트 (...))
    size_t depth = 0, curStart = std::string::npos;
    size_t lastStart = std::string::npos, lastEnd = std::string::npos;
    for (size_t i = 0; i < instText.size(); ++i) {
        char c = instText[i];
        if (c == '(') {
            if (depth == 0) curStart = i;
            depth++;
        } else if (c == ')') {
            if (depth > 0) {
                depth--;
                if (depth == 0 && curStart != std::string::npos) {
                    lastStart = curStart;
                    lastEnd   = i;
                }
            }
        }
    }
    if (lastStart == std::string::npos || lastEnd == std::string::npos || lastEnd <= lastStart)
        return out;

    std::string inside = trim(instText.substr(lastStart + 1, lastEnd - lastStart - 1));
    if (inside.empty()) return out;

    // 최상위 콤마 기준으로 split (expr 내부 콤마는 깊이로 보호)
    std::vector<std::string> toks;
    depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < inside.size(); ++i) {
        char c = inside[i];
        if (c == '(') depth++;
        else if (c == ')') { if (depth > 0) depth--; }
        else if (c == ',' && depth == 0) {
            toks.push_back(trim(inside.substr(start, i - start)));
            start = i + 1;
        }
    }
    if (start < inside.size())
        toks.push_back(trim(inside.substr(start)));

    // ".port(expr)" 토큰만 수집
    for (auto& t : toks) {
        if (t.empty() || t[0] != '.') continue;
        size_t lp = t.find('(');
        size_t rp = t.rfind(')');
        if (lp == std::string::npos || rp == std::string::npos || rp <= lp) continue;

        std::string port = trim(t.substr(1, lp - 1));                  // '.' 다음부터 '(' 전까지
        std::string expr = trim(t.substr(lp + 1, rp - lp - 1));         // 괄호 안
        if (!port.empty() && !expr.empty())
            out.emplace_back(std::move(port), std::move(expr));
    }
    return out;
}

// named 파라미터 오버라이드만 추출: "#(.NAME(EXPR), ...)"
static std::vector<std::pair<std::string, std::string>>
extractNamedParamOverrides(const std::string& instText) {
    std::vector<std::pair<std::string, std::string>> out;
    if (instText.empty()) return out;

    // "#(" 블록의 괄호 범위를 찾는다 (첫 번째 #() 만 처리)
    size_t hash = instText.find("#");
                std::cout << instText<<"here3\n";
    if (hash == std::string::npos) return out;

    // 공백 건너뛰고 '(' 찾기
    size_t i = hash + 1;
    while (i < instText.size() && isspace(static_cast<unsigned char>(instText[i]))) i++;

    if (i >= instText.size() || instText[i] != '(') return out;

    // 매칭되는 ')' 위치 찾기 (중첩 괄호 고려)
    size_t start = i; // '(' 위치
    int depth = 0;
    size_t end = std::string::npos;
    for (size_t j = start; j < instText.size(); ++j) {
        char c = instText[j];
        if (c == '(') depth++;
        else if (c == ')') {
            depth--;
            if (depth == 0) { end = j; break; }
        }
    }

    if (end == std::string::npos || end <= start) return out;

    // #(... ) 내부 텍스트
    std::string inside = trim(instText.substr(start + 1, end - start - 1));
    if (inside.empty()) return out;

    // 최상위 콤마 기준 분리 (expr 내부 괄호/콤마는 깊이로 보호)
    std::vector<std::string> toks;
    depth = 0;
    size_t s = 0;
    for (size_t k = 0; k < inside.size(); ++k) {
        char c = inside[k];
        if (c == '(') depth++;
        else if (c == ')') { if (depth > 0) depth--; }
        else if (c == ',' && depth == 0) {
            toks.push_back(trim(inside.substr(s, k - s)));
            s = k + 1;
        }
    }
    if (s < inside.size())
        toks.push_back(trim(inside.substr(s)));

    // ".NAME(EXPR)"만 수집
    for (auto& t : toks) {
        if (t.empty() || t[0] != '.') continue;
        size_t lp = t.find('(');
        size_t rp = t.rfind(')');
        if (lp == std::string::npos || rp == std::string::npos || rp <= lp) continue;

        std::string name = trim(t.substr(1, lp - 1));               // '.' 다음부터 '(' 전까지
        std::string expr = trim(t.substr(lp + 1, rp - lp - 1));      // 괄호 안
        if (!name.empty() && !expr.empty())
            out.emplace_back(std::move(name), std::move(expr));
    }
    return out;
}


template <class Arr>
static inline std::optional<size_t> findIndexByName(Arr& a, const std::string& keyName) {
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].contains("name") && a[i]["name"] == keyName) return i;
    return std::nullopt;
}

static inline bool push_unique_int(json& arr, int v) {
    for (const auto& x : arr) if (x == v) return false;
    arr.push_back(v);
    return true;
}

static inline bool has_pair(const json& arr, const std::string& lhs, const std::string& rhs) {
    for (const auto& a : arr)
        if (a.contains("lhs") && a.contains("rhs") && a["lhs"] == lhs && a["rhs"] == rhs) return true;
    return false;
}

// 9.1 호환: syntax->toString()에서 @(...)만 슬라이스 (원 코드 유지)
static std::vector<std::string> extractSensitivityFromSyntaxText(const std::string& txt) {
    std::vector<std::string> sens;
    auto at = txt.find("@(");
    if (at == std::string::npos) return sens;
    auto close = txt.find(')', at + 2);
    if (close == std::string::npos) return sens;

    std::string inside = trim(txt.substr(at + 2, close - (at + 2)));

    std::vector<std::string> tmp;
    std::string s = inside;
    while (true) {
        auto p = s.find("or");
        std::string tok = trim(p == std::string::npos ? s : s.substr(0, p));
        if (!tok.empty()) tmp.push_back(tok);
        if (p == std::string::npos) break;
        s = trim(s.substr(p + 2));
    }
    for (auto& t : tmp) {
        size_t start = 0;
        while (true) {
            auto c = t.find(',', start);
            auto part = trim(t.substr(start, c == std::string::npos ? std::string::npos : c - start));
            if (!part.empty()) sens.push_back(part);
            if (c == std::string::npos) break;
            start = c + 1;
        }
    }
    return sens;
}

// -----------------------------
// Core collector (same behavior as original)
// -----------------------------
static void printModuleHierarchyAndCollect(const InstanceSymbol& inst,
                                           json& modulesObj,                // jmodules["modules"]
                                           std::unordered_set<std::string>& seenDefs,
                                           int indent = 0) {
    // 모듈 정의 엔트리 보장
    const auto& def = inst.getDefinition();
    const std::string defName(def.name);

    if (seenDefs.insert(defName).second) {
        modulesObj[defName] = {
            {"params", json::array()},
            {"ports", json::array()},
            {"locals", json::array()}
        };
    }
    auto& jmod = modulesObj[defName];

    // ---------- params ----------
    auto& jparams = jmod["params"];
    for (const auto& pb : inst.body.getParameters()) {
        const auto& sym = pb->symbol;
        if (sym.kind != SymbolKind::Parameter) continue;

        const auto& p = sym.as<ParameterSymbol>();
        const std::string pname(p.name);
        const std::string pval  = p.getValue().toString();

        if (auto idx = findIndexByName(jparams, pname)) {
            auto& vals = jparams[*idx]["values"];
            bool exists = false;
            for (const auto& v : vals) if (v == pval) { exists = true; break; }
            if (!exists) vals.push_back(pval);
        } else {
            jparams.push_back({{"name", pname}, {"values", json::array({pval})}});
        }
    }

    // ---------- ports ----------
    auto& jports = jmod["ports"];
    for (const auto* sym : inst.body.getPortList()) {
        if (const auto* port = sym->as_if<PortSymbol>()) {
            const auto& t = port->getType();
            const int  width   = t.getBitWidth();
            const bool signed_ = t.isSigned();
            const bool four    = t.isFourState();
            const bool isNet   = port->isNetPort();

            std::string dir = "unknown";
            switch (port->direction) {
                case ArgumentDirection::In:    dir = "input";  break;
                case ArgumentDirection::Out:   dir = "output"; break;
                case ArgumentDirection::InOut: dir = "inout";  break;
                default: break;
            }

            const std::string pname(port->name);
            if (auto idx = findIndexByName(jports, pname)) {
                auto& pj = jports[*idx];
                if (!pj.contains("width_values")) pj["width_values"] = json::array();
                auto& wvals = pj["width_values"];
                push_unique_int(wvals, width);
                pj["varies"] = (wvals.size() > 1);
            } else {
                jports.push_back({
                    {"name", pname},
                    {"dir", dir},
                    {"type", isNet ? "wire" : "logic"},
                    {"signed", signed_},
                    {"state", four ? "4state" : "2state"},
                    {"width_values", json::array({width})},
                    {"varies", false}
                });
            }
        }
    }

    // ---------- locals (exclude port backing symbols) ----------
    std::unordered_set<const Symbol*> portInternals;
    for (const auto* psym : inst.body.getPortList())
        if (const auto* p = psym->as_if<PortSymbol>())
            if (p->internalSymbol) portInternals.insert(p->internalSymbol);

    auto& jlocals = jmod["locals"];
    for (const Symbol& m : inst.body.members()) {
        if (portInternals.count(&m)) continue;

        std::string ltype;
        if (m.kind == SymbolKind::Variable)      ltype = "logic";
        else if (m.kind == SymbolKind::Net)      ltype = "wire";
        else continue;

        const auto& t = m.getDeclaredType()->getType();
        const int  width = t.getBitWidth();
        const bool sgn   = t.isSigned();
        const bool four  = t.isFourState();
        const std::string lname(m.name);

        if (auto idx = findIndexByName(jlocals, lname)) {
            auto& entry = jlocals[*idx];
            if (!entry.contains("width_values")) entry["width_values"] = json::array();
            auto& wvals = entry["width_values"];
            push_unique_int(wvals, width);
            entry["varies"] = (wvals.size() > 1);
        } else {
            jlocals.push_back({
                {"name", lname},
                {"type", ltype},
                {"signed", sgn},
                {"state", four ? "4state" : "2state"},
                {"width_values", json::array({width})},
                {"varies", false}
            });
        }
    }

    // ---------- continuous assigns (원 코드 로직 유지) ----------
    if (!jmod.contains("assigns")) jmod["assigns"] = json::array();
    auto& jassigns = jmod["assigns"];

    for (const Symbol& m : inst.body.members()) {
        if (const auto* ca = m.as_if<ContinuousAssignSymbol>()) {
            const auto& expr = ca->getAssignment();
            if (const auto* ax = expr.as_if<AssignmentExpression>()) {
                std::string lhs, rhs;
                if (ax->left().syntax)  lhs = trim(ax->left().syntax->toString());
                if (ax->right().syntax) rhs = trim(ax->right().syntax->toString());
                if (!lhs.empty() && !rhs.empty() && !has_pair(jassigns, lhs, rhs))
                    jassigns.push_back({{"lhs", lhs}, {"rhs", rhs}});
            } else {
                std::cout << "assign missed\n"; // 원 출력 유지
            }
        }
    }

    // ---------- always_ff assigns (얕은 깊이 처리 유지) ----------
    if (!jmod.contains("always_ff_assigns")) jmod["always_ff_assigns"] = json::array();
    auto& jffAssigns = jmod["always_ff_assigns"];

    auto collectFromExprStmt = [&](const ExpressionStatement& es) {
        const auto& e = es.expr.unwrapImplicitConversions();
        if (const auto* ax = e.as_if<AssignmentExpression>()) {
            std::string lhs, rhs;
            if (ax->left().syntax)  lhs = trim(ax->left().syntax->toString());
            if (ax->right().syntax) rhs = trim(ax->right().syntax->toString());
            if (!lhs.empty() && !rhs.empty() && !has_pair(jffAssigns, lhs, rhs))
                jffAssigns.push_back({{"lhs", lhs}, {"rhs", rhs}});
        }
    };

    auto handleBlockBody = [&](const Statement& body) {
        using SK = StatementKind;
        if (body.kind == SK::List) {
            const auto& lst = body.as<StatementList>();
            for (const auto* sp : lst.list) {
                if (!sp) continue;
                if (sp->kind == SK::ExpressionStatement)
                    collectFromExprStmt(sp->as<ExpressionStatement>());
                else if (sp->kind == SK::Conditional) {
                    const auto& cs = sp->as<ConditionalStatement>();
                    if (cs.ifTrue.kind == SK::ExpressionStatement)
                        collectFromExprStmt(cs.ifTrue.as<ExpressionStatement>());
                    if (cs.ifFalse && cs.ifFalse->kind == SK::ExpressionStatement)
                        collectFromExprStmt(cs.ifFalse->as<ExpressionStatement>());
                }
            }
        } else if (body.kind == SK::ExpressionStatement) {
            collectFromExprStmt(body.as<ExpressionStatement>());
        } else if (body.kind == SK::Conditional) {
            const auto& cs = body.as<ConditionalStatement>();
            if (cs.ifTrue.kind == SK::ExpressionStatement)
                collectFromExprStmt(cs.ifTrue.as<ExpressionStatement>());
            if (cs.ifFalse && cs.ifFalse->kind == SK::ExpressionStatement)
                collectFromExprStmt(cs.ifFalse->as<ExpressionStatement>());
        }
    };

    for (const Symbol& m : inst.body.members()) {
        const auto* pb = m.as_if<ProceduralBlockSymbol>();
        if (!pb || pb->procedureKind != ProceduralBlockKind::AlwaysFF) continue;

        const auto& root = pb->getBody();
        using SK = StatementKind;

        if (root.kind == SK::Timed) {
            const auto& ts = root.as<TimedStatement>();
            const auto& inner = ts.stmt;
            if (inner.kind == SK::Block) {
                const auto& bs = inner.as<BlockStatement>();
                handleBlockBody(bs.body);
            } else if (inner.kind == SK::ExpressionStatement) {
                collectFromExprStmt(inner.as<ExpressionStatement>());
            }
        } else if (root.kind == SK::Block) {
            const auto& bs = root.as<BlockStatement>();
            handleBlockBody(bs.body);
        } else if (root.kind == SK::ExpressionStatement) {
            collectFromExprStmt(root.as<ExpressionStatement>());
        }
    }

    // ---------- hierarchy print (원 코드 유지) ----------
    std::cout << std::string(indent, ' ')
              << inst.name << " (Instance of " << inst.body.name << ")\n";

    for (const Symbol& m : inst.body.members()) {
        if (auto* child = m.as_if<InstanceSymbol>()) {
            printModuleHierarchyAndCollect(*child, modulesObj, seenDefs, indent + 2);
            continue;
        }
        if (auto* arr = m.as_if<InstanceArraySymbol>()) {
            const auto& elems = arr->elements;
            std::string typeName = "<unknown>";
            if (!elems.empty())
                if (auto* first = elems[0]->as_if<InstanceSymbol>())
                    typeName = first->body.name;

            std::cout << std::string(indent + 2, ' ')
                      << arr->name << " [array x" << elems.size()
                      << "] of " << typeName << "\n";

            for (const auto* e : elems)
                if (auto* elemInst = e->as_if<InstanceSymbol>())
                    printModuleHierarchyAndCollect(*elemInst, modulesObj, seenDefs, indent + 4);
            continue;
        }
        if (m.isScope()) {
            const auto& sc = m.as<Scope>();
            for (const Symbol& mm : sc.members()) {
                if (auto* chi = mm.as_if<InstanceSymbol>()) {
                    printModuleHierarchyAndCollect(*chi, modulesObj, seenDefs, indent + 2);
                } else if (auto* arr2 = mm.as_if<InstanceArraySymbol>()) {
                    const auto& elems2 = arr2->elements;
                    std::string t2 = "<unknown>";
                    if (!elems2.empty())
                        if (auto* f2 = elems2[0]->as_if<InstanceSymbol>())
                            t2 = f2->body.name;

                    std::cout << std::string(indent + 2, ' ')
                              << arr2->name << " [array x" << elems2.size()
                              << "] of " << t2 << "\n";

                    for (const auto* e : elems2)
                        if (auto* ei = e->as_if<InstanceSymbol>())
                            printModuleHierarchyAndCollect(*ei, modulesObj, seenDefs, indent + 4);
                }
            }
        }
    }
}

static void collectModules(Compilation& C, json& jmodules) {
    json modules = json::object();
    std::unordered_set<std::string> seen;

    for (auto* top : C.getRoot().topInstances)
        printModuleHierarchyAndCollect(*top, modules, seen, /*indent=*/0);

    jmodules = {
        {"schema_version", "0.1"},
        {"modules", modules}
    };
}

// -----------------------------
// Hierarchy collector (names only)
// -----------------------------


// SyntaxNode에서 위로 올려가며 HierarchyInstantiationSyntax를 찾는다.
static const slang::syntax::HierarchyInstantiationSyntax*
findHierarchyInstantiationFromAny(const slang::syntax::SyntaxNode* node) {
    using namespace slang::syntax;
    while (node) {
        if (auto* h = node->as_if<HierarchyInstantiationSyntax>())
            return h;
        node = node->parent;
    }
    return nullptr;
}
static void buildHierarchyNode(const slang::ast::InstanceSymbol& inst,
                               const std::string& parentPath,
                               nlohmann::json& outNode) {
    using namespace slang::ast;

    const std::string instName(inst.name);
    const std::string modName(inst.body.name);

    // 이 노드의 path: parent.path + "." + instName (parent가 비어있으면 instName)
    const std::string myPath = parentPath.empty() ? instName : (parentPath + "." + instName);

    outNode = {
        {"path",   myPath},
        {"inst",   instName},
        {"module", modName},
        {"children", nlohmann::json::array()}
    };
    auto& kids = outNode["children"];

    // (노드 기본 필드 구성 직후에 추가)
    if (inst.getSyntax()) {
        using namespace slang::syntax;

        const SyntaxNode* hisNode = inst.getSyntax();                 // NOTE: SyntaxNode*
        const auto* hinst = findHierarchyInstantiationFromAny(hisNode);

        // ---- (A) 파라미터 오버라이드(named) 수집 ----
        if (hinst && hinst->parameters) {
            nlohmann::json pobj = nlohmann::json::object();

            // parameters: SeparatedSyntaxList<ParameterAssignmentSyntax>
            for (auto* pa : hinst->parameters->parameters) {          // ★ assignments가 아님
                if (!pa) continue;

                // NamedParameterAssignmentSyntax만 처리 (positional 무시)
                if (auto* named = pa->as_if<slang::syntax::NamedParamAssignmentSyntax>()) {
                    std::string pname = std::string(named->name.valueText());
                    std::string pexpr = named->expr ? named->expr->toString() : std::string{};
                    if (!pname.empty() && !pexpr.empty())
                        pobj[pname] = pexpr;                           // 평가 없이 문자열 저장
                }
            }
            if (!pobj.empty())
                outNode["param_overrides"] = std::move(pobj);
        }

        // ---- (B) 포트 매핑(named) 수집: 기존 로직 유지 ----
        if (auto* his = hisNode->as_if<HierarchicalInstanceSyntax>()) {
            std::string txt_ports = his->toString(); // 포트 연결부만 포함
            if (auto pairs = extractNamedPortConns(txt_ports); !pairs.empty()) {
                outNode["conns"] = nlohmann::json::array();
                for (auto& [p, e] : pairs)
                    outNode["conns"].push_back({{"port", p}, {"expr", e}});
            }
        } else {
            // fallback: 드물지만 HierarchicalInstanceSyntax가 아닐 경우
            std::string txt_ports = hisNode->toString();
            if (auto pairs = extractNamedPortConns(txt_ports); !pairs.empty()) {
                outNode["conns"] = nlohmann::json::array();
                for (auto& [p, e] : pairs)
                    outNode["conns"].push_back({{"port", p}, {"expr", e}});
            }
        }
    }

    // 1) 직속 하위 단일 인스턴스
    for (const Symbol& m : inst.body.members()) {
        if (auto* child = m.as_if<InstanceSymbol>()) {
            nlohmann::json childNode;
            buildHierarchyNode(*child, myPath, childNode);
            kids.push_back(std::move(childNode));
        }
    }

    // 2) 인스턴스 배열
    for (const Symbol& m : inst.body.members()) {
        if (auto* arr = m.as_if<InstanceArraySymbol>()) {
            const auto& elems = arr->elements;
            for (size_t i = 0; i < elems.size(); ++i) {
                if (auto* elemInst = elems[i]->as_if<InstanceSymbol>()) {
                    // 배열 인덱스를 path에 명시 (inst 배열 이름 기준으로 경로 보존)
                    // path는 [...].arrName[i].elemInstName 형태가 아니라
                    // top.arrName[i].elemInstName 같은 꼴이 되므로, 여기서는
                    // elemInst 자체 이름을 그대로 써도 무방함.
                    nlohmann::json childNode;
                    buildHierarchyNode(*elemInst, myPath + "." + std::string(arr->name) + "[" + std::to_string(i) + "]", childNode);
                    kids.push_back(std::move(childNode));
                }
            }
        }
    }

    // 3) nested scopes (generate blocks 등) 내부의 인스턴스
    for (const Symbol& m : inst.body.members()) {
        if (m.isScope()) {
            const auto& sc = m.as<Scope>();
            for (const Symbol& mm : sc.members()) {
                if (auto* chi = mm.as_if<InstanceSymbol>()) {
                    nlohmann::json childNode;
                    buildHierarchyNode(*chi, myPath, childNode);
                    kids.push_back(std::move(childNode));
                } else if (auto* arr2 = mm.as_if<InstanceArraySymbol>()) {
                    const auto& elems2 = arr2->elements;
                    for (size_t i = 0; i < elems2.size(); ++i) {
                        if (auto* ei = elems2[i]->as_if<InstanceSymbol>()) {
                            nlohmann::json childNode;
                            buildHierarchyNode(*ei, myPath + "." + std::string(arr2->name) + "[" + std::to_string(i) + "]", childNode);
                            kids.push_back(std::move(childNode));
                        }
                    }
                }
            }
        }
    }
}

void collectHierarchy(slang::ast::Compilation& C, nlohmann::json& jhier) {
    jhier = nlohmann::json::object();
    jhier["top_instances"] = nlohmann::json::array();

    auto& root = C.getRoot();
    for (auto* top : root.topInstances) {
        nlohmann::json node;
        buildHierarchyNode(*top, /*parentPath=*/"", node);
        jhier["top_instances"].push_back(std::move(node));
    }
}



int main(int argc, char** argv) {
    std::string filename = (argc > 1) ? argv[1] : "adder.sv";
    auto treeExp = SyntaxTree::fromFile(filename);
    if (!treeExp) {
        auto [ec, path] = treeExp.error();
        std::cerr << "Failed: " << path << ": " << ec.message() << "\n";
        return 1;
    }

    Compilation C;
    C.addSyntaxTree(treeExp.value());
    if (!C.getAllDiagnostics().empty()) return 1;

    std::cout << "Top-level definitions:\n";
    for (auto def : C.getDefinitions())
        std::cout << " - " << def->name << "\n";

    auto& root = C.getRoot();
    for (auto& sym : root.members())
        std::cout << sym.name << " (" << toString(sym.kind) << ")\n";

    for (auto* inst : root.topInstances) {
        std::cout << inst->name << " (Instance of " << inst->body.name << ")\n";
        for (const auto& m : inst->body.members()) {
            std::cout << "  - " << m.name << " - " << toString(m.kind) << "\n";
            if (auto* is = m.as_if<InstanceSymbol>())
                std::cout << is->body.name << "\n";
        }
    }

    // JSON export
    json j;
    j["schema_version"] = "0.1";

    json jmodules;
    collectModules(C, jmodules);
    j["modules"] = jmodules;

    // 새 계층 수집 추가
    json jhier;
    collectHierarchy(C, jhier);
    j["hierarchy"] = jhier;

    std::ofstream("export.json") << j.dump(2);
    std::cout << "✅ JSON exported to export.json\n";
    return 0;
}
