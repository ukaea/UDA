function signal = get_signal(pyuda_signal)
  signal = matpyuda.Signal;
  signal.data = matpyuda.get_attribute_value(pyuda_signal.data);
  if py.hasattr(pyuda_signal, "errors")
    signal.errors = matpyuda.get_attribute_value(pyuda_signal.errors);
  else
    signal.errors = [];
  end
  signal.label = optional_string(pyuda_signal.label);
  signal.units = optional_string(pyuda_signal.units);
  signal.description = optional_string(pyuda_signal.description);
  signal.meta = matpyuda.get_attribute_value(pyuda_signal.meta);

  if py.hasattr(pyuda_signal, "signal_name")
    signal.signal_name = optional_string(pyuda_signal.signal_name);
  elseif isfield(signal.meta, "signal_name")
    signal.signal_name = optional_string(pyuda_signal.meta{"signal_name"});
  else
    signal.signal_name = "";
  end

  dims = pyuda_signal.dims;
  signal.dims = matpyuda.SignalDim.empty(1, 0);
  for index = 1:length(dims)
    dim = matpyuda.SignalDim;
    dim.data = matpyuda.get_attribute_value(dims{index}.data);
    dim.label = optional_string(dims{index}.label);
    dim.units = optional_string(dims{index}.units);
    signal.dims(index) = dim;
  end
end

function value = optional_string(value)
  if isa(value, "py.NoneType")
    value = "";
  elseif isa(value, "py.bytes")
    value = string(value.decode(pyargs("errors", "replace")));
  else
    value = string(value);
  end
end
