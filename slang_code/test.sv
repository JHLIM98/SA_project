// ============================================================
// leaf: 기본 연산 + 비동기 리셋 플립플롭
// ============================================================
module leaf #(parameter WIDTH = 8) (
  input  logic               clk,
  input  logic               rst_n,          // 🔹 추가됨
  input  logic [WIDTH-1:0]   din,
  output wire  [WIDTH-1:0]   dout
);
  logic [WIDTH-1:0] x;
  logic [WIDTH-1:0] sum;
  logic [WIDTH-1:0] dout_reg;

  // 조합 연산
  assign x    = din + 1'b1;
  assign sum  = x + din;
  assign dout = dout_reg;

  // 순차 로직 (비동기 리셋)
  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n)
      dout_reg <= '0;
    else
      dout_reg <= sum;
  end
endmodule


// ============================================================
// subA: leaf 단일 + 배열 인스턴스
// ============================================================
module subA (
  input  logic clk,
  input  logic rst_n        // 🔹 추가됨
);
  // 단일 인스턴스
  leaf #(.WIDTH(4))  u_leaf0 ( .clk(clk), .rst_n(rst_n), .din(), .dout() );

  // 인스턴스 배열
  leaf #(.WIDTH(16)) u_leaf_arr[4] ( .clk(clk), .rst_n(rst_n), .din(), .dout() );
endmodule


// ============================================================
// subB: 파라미터형 인스턴스 배열
// ============================================================
module subB #(parameter N = 3) (
  input  logic clk,
  input  logic rst_n        // 🔹 추가됨
);
  leaf u_leaf_arr[N] ( .clk(clk), .rst_n(rst_n), .din(), .dout() );
endmodule


// ============================================================
// mid: subA + subB 포함
// ============================================================
module mid (
  input  logic clk,
  input  logic rst_n        // 🔹 추가됨
);
  subA u_a ( .clk(clk), .rst_n(rst_n) );

  subB #(.N(2)) u_b_arr[2] ( .clk(clk), .rst_n(rst_n) );

  subB #(.N(4)) u_b_deep ( .clk(clk), .rst_n(rst_n) );
endmodule


// ============================================================
// top: 전체 시스템
// ============================================================
module top (
  input logic clk,
  input logic rst_n          // 🔹 추가됨
);
  mid u_mid0 ( .clk(clk), .rst_n(rst_n) );
  mid u_mid1 ( .clk(clk), .rst_n(rst_n) );
  subA u_top_a ( .clk(clk), .rst_n(rst_n) );
endmodule
