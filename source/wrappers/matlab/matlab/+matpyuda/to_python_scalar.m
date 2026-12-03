function result = to_python_scalar(value)
%TO_PYTHON_SCALAR Convert one MATLAB scalar to the corresponding Python type.

  if ~isscalar(value)
    error("matpyuda:InvalidPropertyValue", ...
      "UDA client properties must be scalar values.");
  end

  if startsWith(class(value), "py.")
    result = value;
  elseif islogical(value)
    result = py.bool(value);
  elseif isinteger(value)
    result = py.int(value);
  elseif isnumeric(value) && isreal(value)
    if isfinite(value) && fix(value) == value
      result = py.int(int64(value));
    else
      result = py.float(value);
    end
  elseif ischar(value) || isstring(value)
    result = py.str(string(value));
  else
    error("matpyuda:UnsupportedPropertyValue", ...
      "Unsupported UDA client property type: %s", class(value));
  end
end
