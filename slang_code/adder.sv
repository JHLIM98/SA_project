// top_adder_chain.sv
`timescale 1ns/1ps

// ── Leaf: adder ──────────────────────────────
module adder (
    input  logic [7:0] a,
    input  logic [7:0] b,
    output logic [7:0] y
);
    // 구조/전달 테스트용: 단순 조합 덧셈\
    logic [7:0] y2;
    assign y = a + b;
endmodule

// ── Top ──────────────────────────────────────
module top (
    input  logic       clk,   // 사용하진 않지만 남겨둠
    input  logic [7:0] a,
    input  logic [7:0] b,
    input  logic [7:0] c,
    output logic [7:0] y
);
    // 중간 연결선
    logic [7:0] y1;

    // 첫 번째 adder: a + b
    adder u_add1 (
        .a (a),
        .b (b),
        .y (y1)
    );

    // 두 번째 adder: (a + b) + c
    adder u_add2 (
        .a (y1),
        .b (c),
        .y (y)
    );
endmodule
