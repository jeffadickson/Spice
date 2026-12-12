// Independently observable 250 ps events for the Spice FST importer.
// Case is significant in HDL. The output pin also appears in a child scope.
module Tap(input logic [7:0] data, output logic parity);
    timeunit 1ns;
    timeprecision 1ps;
    assign parity = ^data;
endmodule

module VerilatorWave;
    timeunit 1ns;
    timeprecision 1ps;
    logic [7:0] data;
    logic ready, Ready;
    wire parity;
    real volts;
    Tap probe(.data(data), .parity(parity));
    initial begin
        $dumpfile("wave.fst");
        $dumpvars(0, VerilatorWave);
        data = 8'h80; ready = 0; Ready = 1; volts = 0.125;
        #250ps data = 8'h03; ready = 1;
        #750ps data = 8'hfe; Ready = 0; volts = -0.75;
        #500ps data = 8'h00; ready = 0; volts = 1.25;
        #250ps $finish;
    end
endmodule
