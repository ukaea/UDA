function data = get_np_data(value)
% Convert a NumPy array or scalar to a MATLAB value with the same axes.
  array = py.numpy.asarray(value);
  shape = cellfun(@double, cell(array.shape));
  dtype = char(array.dtype.name);

  switch dtype
    case 'float32'
      matlab_type = 'single';
    case 'float64'
      matlab_type = 'double';
    case 'bool'
      matlab_type = 'logical';
    case {'int8', 'int16', 'int32', 'int64', 'uint8', 'uint16', 'uint32', 'uint64'}
      matlab_type = dtype;
    case {'complex64', 'complex128'}
      data = complex(matpyuda.get_np_data(array.real), matpyuda.get_np_data(array.imag));
      return
    otherwise
      if string(array.dtype.kind) ~= "U"
        error("matpyuda:UnsupportedNumPyType", ...
          "Unsupported NumPy dtype: %s", string(py.str(array.dtype)));
      end
      items = cell(array.ravel(pyargs("order", "F")).tolist());
      data = strings(1, numel(items));
      for index = 1:numel(items)
        data(index) = string(items{index});
      end
      data = reshape_result(data, shape);
      return
  end

  % Use bytes for wide integers and multidimensional arrays. This preserves
  % all bits and gives MATLAB an explicit column-major buffer to reshape.
  if numel(shape) == 1 && ~ismember(matlab_type, {'int64', 'uint64', 'logical'})
    try
      data = reshape_result(feval(matlab_type, array), shape);
      return
    catch
      % The direct conversion may not work in every interpreter mode (out of process, for one;
      % unverified): fall back to the byte copy below, which handles every supported dtype.
    end
  end

  native = array.astype(array.dtype.newbyteorder('='), pyargs("copy", false));
  bytes = uint8(native.tobytes(pyargs("order", "F")));
  if strcmp(matlab_type, 'logical')
    data = logical(bytes);
  else
    data = typecast(bytes, matlab_type);
  end
  data = reshape_result(data, shape);
end

function data = reshape_result(data, shape)
  if isempty(shape)
    shape = [1, 1];
  elseif isscalar(shape)
    shape = [1, shape];
  end
  data = reshape(data, shape);
end
