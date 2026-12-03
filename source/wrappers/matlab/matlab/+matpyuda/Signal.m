classdef Signal
  % MATLAB representation of a UDA signal.
  properties 
    data
    dims matpyuda.SignalDim
    description
    units
    label
    signal_name
    errors
    meta struct
  end
end
